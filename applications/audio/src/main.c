/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel standalone audio player.  Plays 16-bit PCM WAV files from a
 * FAT volume on the SD/TF card (/SD:) or a USB mass-storage U disk (/USB:)
 * through the internal suniv codec DAC, without LVGL or the display stack.
 *
 * Data flow: the shell hands a job to a worker thread that mounts the
 * volume, parses the WAV header and keeps an eight-block ring buffer topped
 * up from the file.  The codec TX completion callback (system workqueue)
 * drains the ring into the two DMA slots, so slow storage (USB MSC, FatFs)
 * never stalls the audio stream.  Playback is asynchronous so `audio stop`
 * and `audio status` stay available while a file plays.
 *
 * Shell:
 *   audio play <path> [loop]   start a WAV file (asynchronous)
 *   audio stop                 stop the current job
 *   audio status               playback counters and codec DMA stats
 *   audio list <dir>           list files on /SD:, /USB: or /DDR:
 *
 * Optional bench builds can also mount an embedded FAT16 image as /DDR:
 * (boards/ddr_fat.overlay + ddr_fat.conf + AUDIO_DDR_FAT_DIR).
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/audio/codec.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/audio/suniv_codec.h>
#include <zephyr/drivers/regulator.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "medium.h"
#include "wav.h"

#if defined(CONFIG_FILE_SYSTEM)
#include <zephyr/fs/fs.h>
#endif
#if defined(CONFIG_UHC_MUSB_SUNIV)
#include <zephyr/usb/usbh.h>
#endif

#define AUDIO_BLOCK_SIZE 4096U
#define AUDIO_RING_BLOCKS 8U
#define AUDIO_PATH_MAX 96U

enum audio_job_kind {
	AUDIO_JOB_PLAY = 0,
	AUDIO_JOB_LIST,
};

struct audio_job {
	enum audio_job_kind kind;
	bool loop;
	char path[AUDIO_PATH_MAX];
};

/* Worker-visible playback description, printed by `audio status` and
 * protected by cur_info_lock.
 */
struct audio_info {
	char path[AUDIO_PATH_MAX];
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t duration_ms;
};

static struct audio_info cur_info;
static struct k_spinlock cur_info_lock;
/* Loop playback can exceed the 32-bit byte counter over time. */
static struct k_spinlock bytes_lock;
static uint64_t st_bytes_total;

static const struct device *const codec = DEVICE_DT_GET(DT_NODELABEL(codec));

static uint8_t ring_buf[AUDIO_RING_BLOCKS][AUDIO_BLOCK_SIZE] __aligned(32);
static uint8_t read_buf[AUDIO_BLOCK_SIZE] __aligned(32);
static uint8_t silence_block[AUDIO_BLOCK_SIZE] __aligned(32);

static atomic_t ring_wr;
static atomic_t ring_rd;
static atomic_t codec_active;
static atomic_t codec_generation;
static atomic_t producer_eof;
static atomic_t tx_finished;
static atomic_t tx_outstanding;
static atomic_t first_error;
static atomic_t audio_stop;

static atomic_t st_blocks;
static atomic_t st_underruns;
static atomic_t st_drops;
static atomic_t st_loops;
static atomic_t st_read_errors;

static atomic_t audio_busy;
static atomic_t last_result;
static struct audio_job audio_job;
static K_SEM_DEFINE(audio_job_sem, 0, 1);

#if defined(CONFIG_UHC_MUSB_SUNIV)
#define AUDIO_HAS_USB_HOST 1
USBH_CONTROLLER_DEFINE(audio_host, DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0)));
#else
#define AUDIO_HAS_USB_HOST 0
#endif

#if defined(CONFIG_REGULATOR_BQ24259) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(bq24259_otg), okay)
#define AUDIO_HAS_OTG_BOOST 1
static const struct device *const otg_boost =
	DEVICE_DT_GET(DT_NODELABEL(bq24259_otg));
#else
#define AUDIO_HAS_OTG_BOOST 0
#endif

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
#define AUDIO_HAS_DDR_FAT 1

extern const uint8_t ddr_fat_image_start[];
extern const uint8_t ddr_fat_image_end[];

static int audio_ddr_fat_init(void)
{
	uintptr_t dst = (uintptr_t)DT_REG_ADDR(DT_NODELABEL(ddr_fat_mem));
	size_t region = (size_t)DT_REG_SIZE(DT_NODELABEL(ddr_fat_mem));
	size_t len = (size_t)(ddr_fat_image_end - ddr_fat_image_start);

	if (len > region) {
		printk("audio: DDR FAT image too large (%u > %u)\n",
		       (unsigned int)len, (unsigned int)region);
		return -EFBIG;
	}
	memcpy((void *)dst, ddr_fat_image_start, len);
	printk("audio: DDR FAT image %u bytes @ 0x%08x\n", (unsigned int)len,
	       (unsigned int)dst);
	return 0;
}
#else
#define AUDIO_HAS_DDR_FAT 0
#endif

#if AUDIO_HAS_OTG_BOOST
static void otg_boost_work_handler(struct k_work *work);

static K_WORK_DELAYABLE_DEFINE(otg_boost_work, otg_boost_work_handler);

static void otg_boost_work_handler(struct k_work *work)
{
	int ret;

	ARG_UNUSED(work);

	ret = regulator_enable(otg_boost);
	if (ret == 0 || ret == -EALREADY) {
		printk("audio: USB OTG boost on\n");
		return;
	}
	if (ret == -EBUSY) {
		printk("audio: USB OTG boost waits for external VBUS\n");
		(void)k_work_reschedule(&otg_boost_work, K_MSEC(1000));
		return;
	}
	printk("audio: USB OTG boost failed (%d)\n", ret);
}
#endif

#if AUDIO_HAS_USB_HOST
static void audio_usb_host_start(void)
{
	int ret;

#if AUDIO_HAS_OTG_BOOST
	(void)k_work_reschedule(&otg_boost_work, K_NO_WAIT);
#endif
	ret = usbh_init(&audio_host);
	if (ret == 0) {
		ret = usbh_enable(&audio_host);
	}
	if (ret != 0) {
		printk("audio: USB host init failed: %d\n", ret);
#if AUDIO_HAS_OTG_BOOST
		(void)k_work_cancel_delayable(&otg_boost_work);
		(void)regulator_disable(otg_boost);
#endif
		return;
	}
	printk("audio: USB host enabled\n");
}
#endif

static void audio_note_error(int ret)
{
	if (ret != 0) {
		(void)atomic_cas(&first_error, 0, ret);
	}
}

static void cur_info_clear(void)
{
	k_spinlock_key_t key = k_spin_lock(&cur_info_lock);

	memset(&cur_info, 0, sizeof(cur_info));
	k_spin_unlock(&cur_info_lock, key);
}

static void cur_info_set(const char *path, uint32_t sample_rate,
			 uint32_t channels, uint32_t duration_ms)
{
	k_spinlock_key_t key = k_spin_lock(&cur_info_lock);

	strncpy(cur_info.path, path, sizeof(cur_info.path) - 1U);
	cur_info.path[sizeof(cur_info.path) - 1U] = '\0';
	cur_info.sample_rate = sample_rate;
	cur_info.channels = channels;
	cur_info.duration_ms = duration_ms;
	k_spin_unlock(&cur_info_lock, key);
}

static void cur_info_get(struct audio_info *info)
{
	k_spinlock_key_t key = k_spin_lock(&cur_info_lock);

	*info = cur_info;
	k_spin_unlock(&cur_info_lock, key);
}

static void st_bytes_add(size_t bytes)
{
	k_spinlock_key_t key = k_spin_lock(&bytes_lock);

	st_bytes_total += (uint64_t)bytes;
	k_spin_unlock(&bytes_lock, key);
}

static uint64_t st_bytes_get(void)
{
	k_spinlock_key_t key = k_spin_lock(&bytes_lock);
	uint64_t bytes = st_bytes_total;

	k_spin_unlock(&bytes_lock, key);
	return bytes;
}

static void st_bytes_reset(void)
{
	k_spinlock_key_t key = k_spin_lock(&bytes_lock);

	st_bytes_total = 0U;
	k_spin_unlock(&bytes_lock, key);
}

/*
 * Submit one block to the codec DAC.  Track every successful submission
 * (including prefilled silence blocks) until its completion callback runs.
 */
static int audio_submit(uint8_t *block)
{
	int ret;

	atomic_inc(&tx_outstanding);
	ret = audio_codec_write(codec, block, AUDIO_BLOCK_SIZE);
	if (ret != 0) {
		atomic_dec(&tx_outstanding);
		atomic_inc(&st_drops);
		audio_note_error(ret);
		return ret;
	}
	atomic_inc(&st_blocks);
	return 0;
}

static bool audio_tx_complete_one(void)
{
	atomic_val_t cur = atomic_get(&tx_outstanding);

	while (cur > 0) {
		if (atomic_cas(&tx_outstanding, cur, cur - 1)) {
			return true;
		}
		cur = atomic_get(&tx_outstanding);
	}
	return false;
}

/*
 * Pull the next data block from the WAV payload.  The last partial block of
 * a non-looping file is zero padded to a full block.  Returns 1 when a block
 * was produced, 0 when the data is exhausted (non-loop only), or -errno.
 * An unexpected EOF before the declared WAV payload is consumed is -EIO.
 */
static int audio_next_block(struct fs_file_t *file, uint32_t data_offset,
			    uint32_t data_size, uint32_t *remaining, bool loop,
			    uint8_t *buf, size_t block_size)
{
	size_t want;
	size_t got = 0U;
	int ret;

	if (*remaining == 0U) {
		if (!loop) {
			return 0;
		}
		ret = fs_seek(file, (off_t)data_offset, FS_SEEK_SET);
		if (ret < 0) {
			return ret;
		}
		*remaining = data_size;
		atomic_inc(&st_loops);
	}

	want = MIN((size_t)*remaining, block_size);
	while (got < want) {
		ssize_t n = fs_read(file, buf + got, want - got);

		if (n < 0) {
			return (int)n;
		}
		if (n == 0) {
			return -EIO;
		}
		got += (size_t)n;
		st_bytes_add((size_t)n);
	}
	*remaining -= (uint32_t)got;
	if (got < block_size) {
		memset(buf + got, 0, block_size - got);
	}
	return 1;
}

/*
 * Codec TX completion callback.  Runs on the system workqueue after the
 * driver has started the next DMA slot (or stopped when none was ready).
 * Must not block: it only pops one ring block or pads with silence.
 */
static void audio_tx_done(const struct device *dev, void *user_data)
{
	uint32_t generation = (uint32_t)(uintptr_t)user_data;
	atomic_val_t rd;
	atomic_val_t wr;
	uint32_t slot;

	ARG_UNUSED(dev);

	if (generation != (uint32_t)atomic_get(&codec_generation) ||
	    !atomic_get(&codec_active) || atomic_get(&first_error) != 0) {
		return;
	}

	if (!audio_tx_complete_one()) {
		return;
	}

	rd = atomic_get(&ring_rd);
	wr = atomic_get(&ring_wr);
	if (rd != wr) {
		slot = (uint32_t)rd & (AUDIO_RING_BLOCKS - 1U);
		if (audio_submit(ring_buf[slot]) == 0) {
			atomic_inc(&ring_rd);
		}
		return;
	}
	if (atomic_get(&producer_eof)) {
		/* Finish only after every submitted block has completed. */
		if (atomic_get(&tx_outstanding) == 0) {
			atomic_set(&tx_finished, 1);
		}
		return;
	}
	/* Storage stalled: keep the DAC running with silence. */
	atomic_inc(&st_underruns);
	(void)audio_submit(silence_block);
}

static int audio_play_job(const struct audio_job *job)
{
	struct fs_file_t file;
	struct wav_info info;
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = AUDIO_ROUTE_PLAYBACK,
	};
	enum audio_medium_id medium = AUDIO_MEDIUM_NONE;
	bool file_open = false;
	bool playback_started = false;
	uint32_t remaining;
	uint32_t duration_ms;
	uint32_t block_ms;
	uint32_t job_generation;
	int64_t started_ms = 0;
	int64_t end_wait_ms = 0;
	atomic_val_t end_wait_rd = 0;
	atomic_val_t end_wait_outstanding = 0;
	bool end_wait_active = false;
	int elapsed_ms = 0;
	int final_err;
	int ret;

	cur_info_clear();
	atomic_clear(&producer_eof);
	atomic_set(&tx_finished, 0);
	atomic_set(&tx_outstanding, 0);
	atomic_clear(&first_error);
	atomic_set(&codec_active, 0);
	job_generation = (uint32_t)atomic_inc(&codec_generation) + 1U;
	if (job_generation == 0U) {
		job_generation = 1U;
		atomic_set(&codec_generation, job_generation);
	}
	atomic_set(&ring_wr, 0);
	atomic_set(&ring_rd, 0);
	atomic_set(&st_blocks, 0);
	atomic_set(&st_underruns, 0);
	atomic_set(&st_drops, 0);
	atomic_set(&st_loops, 0);
	atomic_set(&st_read_errors, 0);
	st_bytes_reset();

	ret = audio_medium_prepare(job->path, &medium);
	if (ret != 0) {
		printk("audio: cannot prepare medium for %s: %d\n", job->path, ret);
		return ret;
	}

	fs_file_t_init(&file);
	ret = fs_open(&file, job->path, FS_O_READ);
	if (ret != 0) {
		audio_note_error(ret);
		printk("audio: open %s failed: %d\n", job->path, ret);
		goto out_release;
	}
	file_open = true;

	ret = wav_parse(&file, &info);
	if (ret != 0) {
		audio_note_error(ret);
		printk("audio: %s: WAV parse failed: %d\n", job->path, ret);
		goto out_close;
	}
	if (!wav_rate_supported(info.sample_rate)) {
		ret = -ENOTSUP;
		audio_note_error(ret);
		printk("audio: %s: %u Hz is not supported by the DAC\n",
		       job->path, (unsigned int)info.sample_rate);
		goto out_close;
	}

	duration_ms = (uint32_t)(((uint64_t)info.data_size * 1000ULL) /
				 ((uint64_t)info.sample_rate * info.block_align));
	cur_info_set(job->path, info.sample_rate, info.channels, duration_ms);
	printk("audio: %s: %u Hz %s 16-bit, %u ms%s\n", job->path,
	       (unsigned int)info.sample_rate,
	       info.channels == 1U ? "mono" : "stereo",
	       (unsigned int)duration_ms, job->loop ? " (loop)" : "");

	ret = fs_seek(&file, (off_t)info.data_offset, FS_SEEK_SET);
	if (ret < 0) {
		audio_note_error(ret);
		printk("audio: seek failed: %d\n", ret);
		goto out_close;
	}

	/* Prefill the ring before touching the DMA so slow media cannot
	 * starve the first blocks.
	 */
	remaining = info.data_size;
	for (uint32_t i = 0U; i < AUDIO_RING_BLOCKS; i++) {
		int have = audio_next_block(&file, info.data_offset,
					    info.data_size, &remaining,
					    job->loop, read_buf,
					    AUDIO_BLOCK_SIZE);

		if (have < 0) {
			atomic_inc(&st_read_errors);
			audio_note_error(have);
			printk("audio: read failed: %d\n", have);
			ret = have;
			goto out_close;
		}
		if (have == 0) {
			atomic_set(&producer_eof, 1);
			break;
		}
		memcpy(ring_buf[i], read_buf, AUDIO_BLOCK_SIZE);
		atomic_inc(&ring_wr);
	}

	cfg.dai_cfg.pcm.dir = AUDIO_DAI_DIR_TX;
	cfg.dai_cfg.pcm.pcm_width = AUDIO_PCM_WIDTH_16_BITS;
	cfg.dai_cfg.pcm.channels = (uint8_t)info.channels;
	cfg.dai_cfg.pcm.block_size = AUDIO_BLOCK_SIZE;
	cfg.dai_cfg.pcm.samplerate = (audio_pcm_rate_t)info.sample_rate;

	ret = audio_codec_configure(codec, &cfg);
	if (ret != 0) {
		audio_note_error(ret);
		printk("audio: codec configure failed: %d\n", ret);
		goto out_close;
	}
	ret = audio_codec_register_done_callback(codec, audio_tx_done,
						 (void *)(uintptr_t)job_generation,
						 NULL, NULL);
	if (ret != 0) {
		audio_note_error(ret);
		printk("audio: register callback failed: %d\n", ret);
		goto out_close;
	}
	audio_codec_start_output(codec);
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_TX);
	if (ret != 0) {
		audio_note_error(ret);
		audio_codec_stop_output(codec);
		printk("audio: start failed: %d\n", ret);
		goto out_close;
	}
	playback_started = true;

	/* Prime both DMA slots from the prefilled ring.  A file shorter than
	 * two blocks is padded with one silence block.
	 */
	started_ms = k_uptime_get();
	atomic_set(&codec_active, 1);
	for (uint32_t i = 0U; i < 2U; i++) {
		atomic_val_t rd = atomic_get(&ring_rd);
		atomic_val_t wr = atomic_get(&ring_wr);
		uint8_t *blk;

		if (rd != wr) {
			blk = ring_buf[(uint32_t)rd & (AUDIO_RING_BLOCKS - 1U)];
		} else {
			blk = silence_block;
		}
		ret = audio_submit(blk);
		if (ret != 0) {
			audio_note_error(ret);
			printk("audio: prime write failed: %d\n", ret);
			atomic_set(&codec_active, 0);
			ret = audio_codec_stop(codec, AUDIO_DAI_DIR_TX);
			if (ret != 0) {
				audio_note_error(ret);
			}
			audio_codec_stop_output(codec);
			playback_started = false;
			goto out_close;
		}
		if (blk != silence_block) {
			atomic_inc(&ring_rd);
		}
	}

	block_ms = (uint32_t)(((uint64_t)AUDIO_BLOCK_SIZE * 1000ULL +
			       (uint64_t)info.sample_rate * info.block_align - 1ULL) /
			      ((uint64_t)info.sample_rate * info.block_align));
	if (block_ms == 0U) {
		block_ms = 1U;
	}

	/* Keep the ring topped up until playback finishes, fails or stops. */
	for (;;) {
		atomic_val_t wr;
		atomic_val_t rd;
		int have;

		if (atomic_get(&first_error) != 0) {
			break;
		}
		if (atomic_get(&tx_finished)) {
			break;
		}
		if (atomic_get(&audio_stop)) {
			break;
		}
		rd = atomic_get(&ring_rd);
		wr = atomic_get(&ring_wr);
		if (atomic_get(&producer_eof) ||
		    ((uint32_t)(wr - rd) >= AUDIO_RING_BLOCKS)) {
			atomic_val_t outstanding = atomic_get(&tx_outstanding);
			int64_t now = k_uptime_get();

			/* Time out a stalled DMA callback both while the ring
			 * is full and during the final EOF drain; any ring_rd or
			 * outstanding progress resets the wait window.
			 */
			if (!end_wait_active || rd != end_wait_rd ||
			    outstanding != end_wait_outstanding) {
				end_wait_ms = now;
				end_wait_rd = rd;
				end_wait_outstanding = outstanding;
				end_wait_active = true;
			} else if (now - end_wait_ms >
				   (int64_t)4 * (int64_t)block_ms + 1000) {
				audio_note_error(-ETIMEDOUT);
				break;
			}
			k_msleep(2);
			continue;
		}
		end_wait_active = false;
		have = audio_next_block(&file, info.data_offset, info.data_size,
					&remaining, job->loop, read_buf,
					AUDIO_BLOCK_SIZE);
		if (have < 0) {
			atomic_inc(&st_read_errors);
			audio_note_error(have);
			break;
		}
		if (have == 0) {
			atomic_set(&producer_eof, 1);
			continue;
		}
		rd = atomic_get(&ring_rd);
		wr = atomic_get(&ring_wr);
		if ((uint32_t)(wr - rd) >= AUDIO_RING_BLOCKS) {
			continue;
		}
		memcpy(ring_buf[(uint32_t)wr & (AUDIO_RING_BLOCKS - 1U)],
		       read_buf, AUDIO_BLOCK_SIZE);
		atomic_inc(&ring_wr);
	}

	atomic_set(&codec_active, 0);
	if (atomic_get(&first_error) == 0 && atomic_get(&tx_finished)) {
		/* Let the codec FIFO drain the last few samples. */
		k_msleep(5);
	}
	ret = audio_codec_stop(codec, AUDIO_DAI_DIR_TX);
	if (ret != 0) {
		audio_note_error(ret);
	}
	audio_codec_stop_output(codec);
	elapsed_ms = (int)(k_uptime_get() - started_ms);

out_close:
	if (file_open) {
		int close_ret = fs_close(&file);

		if (close_ret != 0) {
			audio_note_error(close_ret);
		}
	}
out_release:
	if (medium != AUDIO_MEDIUM_NONE) {
		int release_ret = audio_medium_release(medium);

		if (release_ret != 0) {
			audio_note_error(release_ret);
		}
	}
	final_err = (int)atomic_get(&first_error);
	if (final_err == 0 && ret != 0) {
		final_err = ret;
	}
	if (playback_started) {
		if (final_err != 0) {
			printk("audio: %s failed: %d (%d ms, blocks=%d "
			       "underruns=%d drops=%d loops=%d read_errors=%d)\n",
			       job->path, final_err, elapsed_ms,
			       (int)atomic_get(&st_blocks),
			       (int)atomic_get(&st_underruns),
			       (int)atomic_get(&st_drops),
			       (int)atomic_get(&st_loops),
			       (int)atomic_get(&st_read_errors));
		} else if (atomic_get(&tx_finished)) {
			printk("audio: %s done: %d ms, blocks=%d underruns=%d "
			       "drops=%d loops=%d read_errors=%d\n",
			       job->path, elapsed_ms,
			       (int)atomic_get(&st_blocks),
			       (int)atomic_get(&st_underruns),
			       (int)atomic_get(&st_drops),
			       (int)atomic_get(&st_loops),
			       (int)atomic_get(&st_read_errors));
		} else {
			printk("audio: %s stopped: %d ms, blocks=%d "
			       "underruns=%d drops=%d loops=%d read_errors=%d\n",
			       job->path, elapsed_ms,
			       (int)atomic_get(&st_blocks),
			       (int)atomic_get(&st_underruns),
			       (int)atomic_get(&st_drops),
			       (int)atomic_get(&st_loops),
			       (int)atomic_get(&st_read_errors));
		}
	}
	return final_err;
}

static int audio_list_job(const char *path)
{
#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
	struct fs_dir_t dir;
	struct fs_dirent entry;
	enum audio_medium_id medium = AUDIO_MEDIUM_NONE;
	unsigned int count = 0U;
	bool stopped = false;
	int ret;

	ret = audio_medium_prepare(path, &medium);
	if (ret != 0) {
		printk("audio: cannot prepare medium for %s: %d\n", path, ret);
		return ret;
	}
	fs_dir_t_init(&dir);
	ret = fs_opendir(&dir, path);
	if (ret != 0) {
		printk("audio: open dir %s failed: %d\n", path, ret);
		goto out_release;
	}
	printk("audio: %s\n", path);
	for (;;) {
		if (atomic_get(&audio_stop) != 0) {
			stopped = true;
			ret = 0;
			break;
		}
		ret = fs_readdir(&dir, &entry);
		if (ret != 0) {
			printk("audio: read dir %s failed: %d\n", path, ret);
			break;
		}
		if (entry.name[0] == '\0') {
			ret = 0;
			break;
		}
		if (entry.type == FS_DIR_ENTRY_FILE) {
			printk("  %-36s %u bytes\n", entry.name,
			       (unsigned int)entry.size);
			count++;
		}
	}
	{
		int close_ret = fs_closedir(&dir);

		if (close_ret != 0 && ret == 0) {
			ret = close_ret;
		}
	}
	printk("audio: %u file(s)%s\n", count, stopped ? " (stopped)" : "");
out_release:
	{
		int release_ret = audio_medium_release(medium);

		if (release_ret != 0) {
			printk("audio: release %s failed: %d\n", path,
			       release_ret);
			if (ret == 0) {
				ret = release_ret;
			}
		}
	}
	return ret;
#else
	ARG_UNUSED(path);
	return -ENOTSUP;
#endif
}

static void audio_worker_fn(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		int ret;

		k_sem_take(&audio_job_sem, K_FOREVER);
		if (audio_job.kind == AUDIO_JOB_PLAY) {
			ret = audio_play_job(&audio_job);
		} else {
			ret = audio_list_job(audio_job.path);
		}
		atomic_set(&last_result, ret);
		atomic_set(&audio_busy, 0);
	}
}

K_THREAD_DEFINE(audio_worker_tid, 6144, audio_worker_fn, NULL, NULL, NULL, 5,
		0, 0);

static int cmd_play(const struct shell *sh, size_t argc, char **argv)
{
	const char *path = argv[1];
	bool loop = false;

	if (argc >= 3U) {
		if (strcmp(argv[2], "loop") != 0) {
			shell_error(sh, "usage: audio play <path> [loop]");
			return -EINVAL;
		}
		loop = true;
	}
	if (strlen(path) >= AUDIO_PATH_MAX) {
		shell_error(sh, "path too long (max %u)", AUDIO_PATH_MAX - 1U);
		return -EINVAL;
	}
	if (strncmp(path, "/SD:", 4U) != 0 && strncmp(path, "/USB:", 5U) != 0 &&
	    strncmp(path, "/DDR:", 5U) != 0) {
		shell_error(sh, "path must start with /SD:, /USB: or /DDR:");
		return -EINVAL;
	}
	if (atomic_cas(&audio_busy, 0, 1) == false) {
		shell_error(sh, "audio is busy; run 'audio stop' first");
		return -EBUSY;
	}
	atomic_clear(&audio_stop);
	audio_job.kind = AUDIO_JOB_PLAY;
	audio_job.loop = loop;
	strncpy(audio_job.path, path, sizeof(audio_job.path) - 1U);
	audio_job.path[sizeof(audio_job.path) - 1U] = '\0';
	k_sem_give(&audio_job_sem);
	shell_print(sh, "audio: play requested: %s%s", path,
		    loop ? " (loop)" : "");
	return 0;
}

static int cmd_stop(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!atomic_get(&audio_busy)) {
		shell_print(sh, "audio: idle");
		return 0;
	}
	atomic_set(&audio_stop, 1);
	for (int i = 0; i < 300 && atomic_get(&audio_busy); i++) {
		k_msleep(10);
	}
	if (atomic_get(&audio_busy)) {
		shell_print(sh, "audio: stop requested");
	} else {
		shell_print(sh, "audio: stopped");
	}
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct audio_info info;
	struct suniv_codec_stats stats;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	cur_info_get(&info);
	shell_print(sh, "state=%s last_result=%d",
		    atomic_get(&audio_busy) ? "busy" : "idle",
		    (int)atomic_get(&last_result));
	if (info.sample_rate != 0U) {
		shell_print(sh, "file: %s (%u Hz %s 16-bit, %u ms)",
			    info.path, (unsigned int)info.sample_rate,
			    info.channels == 1U ? "mono" : "stereo",
			    (unsigned int)info.duration_ms);
	}
	shell_print(sh, "app: blocks=%d underruns=%d drops=%d loops=%d "
		    "read_errors=%d bytes=%llu",
		    (int)atomic_get(&st_blocks), (int)atomic_get(&st_underruns),
		    (int)atomic_get(&st_drops), (int)atomic_get(&st_loops),
		    (int)atomic_get(&st_read_errors),
		    (unsigned long long)st_bytes_get());
	if (suniv_codec_get_stats(codec, &stats) == 0) {
		shell_print(sh, "driver: tx=%u tx_underrun=%u tx_overrun=%u "
			    "tx_err=%u rx=%u rx_overrun=%u rx_err=%u",
			    stats.tx_blocks, stats.tx_underruns,
			    stats.tx_overruns, stats.tx_errors, stats.rx_blocks,
			    stats.rx_overruns, stats.rx_errors);
	} else {
		shell_print(sh, "driver: stats unavailable");
	}
	return 0;
}

static int cmd_list(const struct shell *sh, size_t argc, char **argv)
{
	const char *path = argv[1];

	if (strcmp(path, "/SD:") != 0 && strcmp(path, "/USB:") != 0 &&
	    strcmp(path, "/DDR:") != 0) {
		shell_error(sh, "usage: audio list /SD: | /USB: | /DDR:");
		return -EINVAL;
	}
	if (atomic_cas(&audio_busy, 0, 1) == false) {
		shell_error(sh, "audio is busy; run 'audio stop' first");
		return -EBUSY;
	}
	atomic_clear(&audio_stop);
	audio_job.kind = AUDIO_JOB_LIST;
	audio_job.loop = false;
	strncpy(audio_job.path, path, sizeof(audio_job.path) - 1U);
	audio_job.path[sizeof(audio_job.path) - 1U] = '\0';
	k_sem_give(&audio_job_sem);
	shell_print(sh, "audio: list requested: %s", path);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(
	audio_cmds,
	SHELL_CMD_ARG(play, NULL, "Play WAV: play <path> [loop]",
		      cmd_play, 2, 1),
	SHELL_CMD(stop, NULL, "Stop current playback/list", cmd_stop),
	SHELL_CMD(status, NULL, "Show playback and codec DMA counters",
		  cmd_status),
	SHELL_CMD_ARG(list, NULL, "List files: list /SD: | /USB: | /DDR:",
		      cmd_list, 2, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(audio, &audio_cmds,
		   "WAV (PCM16) audio player over /SD:, /USB: or /DDR:", NULL);

int main(void)
{
	printk("audio: WAV (PCM16) playback from /SD:, /USB: or /DDR:\n");
	printk("Commands: audio play <path> [loop] | stop | status | list <dir>\n");

	if (!device_is_ready(codec)) {
		printk("audio: codec is not ready\n");
	}

#if AUDIO_HAS_DDR_FAT
	(void)audio_ddr_fat_init();
#endif
#if AUDIO_HAS_USB_HOST
	audio_usb_host_start();
#endif

	return 0;
}
