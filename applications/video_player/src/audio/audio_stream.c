/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * AAC-LC stream producer, MP4 sample reader and PCM ring buffer.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/media/aac.h>
#include <zephyr/media/mp4.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "audio_internal.h"
#include "audio_stream.h"
#include "media_time.h"
#include "video_file.h"

#if VIDEO_AUDIO_DEVICE

#define AUDIO_RING_BYTES     65536U
#define AUDIO_RING_MASK      (AUDIO_RING_BYTES - 1U)
#define AUDIO_PENDING_BYTES  (AUDIO_MAX_BLOCK * 2U)
#define AUDIO_PREFILL_BLOCKS 6U
#define AUDIO_THREAD_STACK   8192
#define AUDIO_THREAD_PRIO    6

struct audio_stream_state {
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t block_samples;
	uint32_t block_bytes;
	uint32_t prefill_bytes;
	uint32_t aac_frames;
	uint64_t decode_us;
	uint32_t duration_ms;
};

static struct audio_stream_state stream;
static struct k_spinlock stream_lock;
static struct k_spinlock ring_lock;
static K_THREAD_STACK_DEFINE(audio_stack, AUDIO_THREAD_STACK);
static struct k_thread audio_thread;
static K_SEM_DEFINE(prefill_sem, 0, 1);
static K_SEM_DEFINE(space_sem, 0, 1);
static atomic_t prefill_done;

static struct video_file audio_file;
static bool audio_file_open;
static bool worker_started;
static int64_t start_media_us;
static uint32_t first_index;
static uint32_t track_id;
static struct mp4_track track_info;
static struct aac_decoder decoder;
static union mp4_workspace audio_demux;
static uint64_t source_size;
static uint64_t source_pos = UINT64_MAX;

static uint8_t ring_buf[AUDIO_RING_BYTES] __aligned(32);
static uint32_t ring_rd;
static uint32_t ring_wr;
static bool ring_eof;

static uint8_t read_buf[AUDIO_MAX_AAC_BYTES] __aligned(32);
static int16_t pcm_buf[AAC_DECODER_PCM16_SAMPLES] __aligned(32);
static uint8_t pending_buf[AUDIO_PENDING_BYTES] __aligned(32);
static size_t pending_len;
static uint8_t silence_block[AUDIO_MAX_BLOCK];

static bool audio_rate_supported(uint32_t rate)
{
	switch (rate) {
	case 8000:
	case 11025:
	case 12000:
	case 16000:
	case 22050:
	case 24000:
	case 32000:
	case 44100:
	case 48000:
	case 88200:
	case 96000:
		return true;
	default:
		return false;
	}
}

static bool ring_is_eof(void)
{
	k_spinlock_key_t key = k_spin_lock(&ring_lock);
	bool eof = ring_eof;

	k_spin_unlock(&ring_lock, key);
	return eof;
}

static bool ring_has_data(void)
{
	k_spinlock_key_t key = k_spin_lock(&ring_lock);
	bool has_data = ring_wr != ring_rd;

	k_spin_unlock(&ring_lock, key);
	return has_data;
}

static void ring_mark_eof(void)
{
	k_spinlock_key_t key = k_spin_lock(&ring_lock);

	ring_eof = true;
	k_spin_unlock(&ring_lock, key);
	k_sem_give(&prefill_sem);
}

static void ring_reset(void)
{
	k_spinlock_key_t key = k_spin_lock(&ring_lock);

	ring_rd = 0;
	ring_wr = 0;
	ring_eof = false;
	k_spin_unlock(&ring_lock, key);
	atomic_clear(&prefill_done);
	k_sem_reset(&prefill_sem);
	k_sem_reset(&space_sem);
}

static void signal_prefill_if_ready(uint32_t used)
{
	if (!atomic_get(&prefill_done) && used >= stream.prefill_bytes) {
		atomic_set(&prefill_done, 1);
		k_sem_give(&prefill_sem);
	}
}

/* Write one complete PCM block. Blocks are emitted only at block_bytes
 * boundaries, so the consumer sees aligned blocks until the final partial
 * block, which is published together with ring_eof.
 */
static int ring_write_block(const uint8_t *block, uint32_t bytes)
{
	for (;;) {
		if (audio_is_cancelled()) {
			return -ECANCELED;
		}
		k_spinlock_key_t key = k_spin_lock(&ring_lock);
		uint32_t used = ring_wr - ring_rd;
		uint32_t space = AUDIO_RING_BYTES - used;

		if (space >= bytes) {
			uint32_t pos = ring_wr & AUDIO_RING_MASK;
			size_t first = MIN((size_t)bytes, (size_t)(AUDIO_RING_BYTES - pos));

			memcpy(ring_buf + pos, block, first);
			if (bytes > first) {
				memcpy(ring_buf, block + first, bytes - first);
			}
			ring_wr += bytes;
			used += bytes;
			k_spin_unlock(&ring_lock, key);
			signal_prefill_if_ready(used);
			return 0;
		}
		k_spin_unlock(&ring_lock, key);
		k_sem_take(&space_sem, K_MSEC(20));
	}
}

static int ring_write_final(const uint8_t *partial, size_t bytes)
{
	for (;;) {
		if (audio_is_cancelled()) {
			ring_mark_eof();
			return -ECANCELED;
		}
		k_spinlock_key_t key = k_spin_lock(&ring_lock);
		uint32_t used = ring_wr - ring_rd;
		uint32_t space = AUDIO_RING_BYTES - used;

		if (space >= bytes) {
			if (bytes > 0U) {
				uint32_t pos = ring_wr & AUDIO_RING_MASK;
				size_t first = MIN(bytes, (size_t)(AUDIO_RING_BYTES - pos));

				memcpy(ring_buf + pos, partial, first);
				if (bytes > first) {
					memcpy(ring_buf, partial + first, bytes - first);
				}
				ring_wr += (uint32_t)bytes;
				used += (uint32_t)bytes;
			}
			ring_eof = true;
			k_spin_unlock(&ring_lock, key);
			signal_prefill_if_ready(used);
			k_sem_give(&prefill_sem);
			return 0;
		}
		k_spin_unlock(&ring_lock, key);
		k_sem_take(&space_sem, K_MSEC(20));
	}
}

static bool ring_take_block(uint8_t *dst, uint32_t bytes)
{
	bool have = false;
	k_spinlock_key_t key = k_spin_lock(&ring_lock);
	uint32_t used = ring_wr - ring_rd;

	if (used >= bytes) {
		uint32_t pos = ring_rd & AUDIO_RING_MASK;
		size_t first = MIN((size_t)bytes, (size_t)(AUDIO_RING_BYTES - pos));

		memcpy(dst, ring_buf + pos, first);
		if (bytes > first) {
			memcpy(dst + first, ring_buf, bytes - first);
		}
		ring_rd += bytes;
		have = true;
	} else if (used > 0U && ring_eof) {
		uint32_t pos = ring_rd & AUDIO_RING_MASK;
		size_t first = MIN((size_t)used, (size_t)(AUDIO_RING_BYTES - pos));

		memcpy(dst, ring_buf + pos, first);
		if (used > first) {
			memcpy(dst + first, ring_buf, used - first);
		}
		memset(dst + used, 0, bytes - used);
		ring_rd += used;
		have = true;
	}
	k_spin_unlock(&ring_lock, key);
	if (have) {
		k_sem_give(&space_sem);
	}
	return have;
}

static int emit_bytes(const uint8_t *src, size_t len)
{
	while (len > 0U) {
		if (audio_is_cancelled()) {
			return -ECANCELED;
		}
		uint32_t block_bytes = stream.block_bytes;
		size_t room = block_bytes - pending_len;
		size_t take = MIN(room, len);

		memcpy(pending_buf + pending_len, src, take);
		pending_len += take;
		src += take;
		len -= take;
		if (pending_len == block_bytes) {
			int rc = ring_write_block(pending_buf, block_bytes);

			if (rc != 0) {
				return rc;
			}
			pending_len = 0U;
		}
	}
	return 0;
}

static int emit_silence(size_t bytes)
{
	while (bytes > 0U) {
		size_t chunk = MIN(bytes, sizeof(silence_block));
		int rc = emit_bytes(silence_block, chunk);

		if (rc != 0) {
			return rc;
		}
		bytes -= chunk;
	}
	return 0;
}

static int audio_read_at(void *ctx, uint64_t off, void *dst, size_t len)
{
	ARG_UNUSED(ctx);
	if (audio_is_cancelled()) {
		return -ECANCELED;
	}
	if (off > source_size || len > source_size - off || (off_t)off < 0 ||
	    (uint64_t)(off_t)off != off) {
		return -EOVERFLOW;
	}
	if (off != source_pos) {
		int rc = fs_seek(&audio_file.file, (off_t)off, FS_SEEK_SET);

		if (rc) {
			source_pos = UINT64_MAX;
			return rc;
		}
		source_pos = off;
	}
	uint8_t *out = dst;

	while (len > 0U) {
		if (audio_is_cancelled()) {
			source_pos = UINT64_MAX;
			return -ECANCELED;
		}
		ssize_t n = fs_read(&audio_file.file, out, len);

		if (n <= 0) {
			source_pos = UINT64_MAX;
			return n < 0 ? (int)n : -EIO;
		}
		source_pos += (uint64_t)n;
		out += n;
		len -= (size_t)n;
	}
	return 0;
}

static int configure_aac(const struct mp4_track *track, uint32_t *rate_out,
			 uint32_t *channels_out)
{
	int rc;

	if (track == NULL || track->codec != MP4_AAC || track->audio_config == NULL ||
	    track->audio_config_size == 0U || track->audio_config_size > AUDIO_MAX_ASC) {
		return -ENOTSUP;
	}
	rc = aac_decoder_init(&decoder);
	if (rc != 0) {
		return rc;
	}
	rc = aac_decoder_configure(&decoder, track->audio_config, track->audio_config_size);
	if (rc != 0) {
		return rc;
	}
	uint32_t rate = aac_decoder_sample_rate(&decoder);
	uint32_t channels = aac_decoder_channels(&decoder);

	if (!audio_rate_supported(rate) || channels == 0U ||
	    channels > AAC_DECODER_MAX_CHANNELS) {
		return -ENOTSUP;
	}
	*rate_out = rate;
	*channels_out = channels;
	return 0;
}

int audio_stream_validate(const struct mp4_track *track)
{
	uint32_t rate;
	uint32_t channels;

	return configure_aac(track, &rate, &channels);
}

static void audio_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	const uint32_t sample_rate = stream.sample_rate;
	const uint32_t channels = stream.channels;
	const int64_t edit_end_us = track_edit_end_us(&track_info);
	const int64_t segment_start_us = start_media_us;
	int64_t cursor_us = segment_start_us;
	uint32_t index = first_index;
	int error = 0;

	pending_len = 0U;

	while (index < track_info.samples) {
		if (audio_is_cancelled()) {
			break;
		}
		struct mp4_sample sample;

		int rc = mp4_sample_get(&audio_demux, track_id, index, &sample);

		if (rc != 0) {
			if (!audio_is_cancelled()) {
				error = rc;
				audio_note_error(rc);
			}
			break;
		}
		if (sample.size == 0U || sample.size > sizeof(read_buf)) {
			error = sample.size == 0U ? -EBADMSG : -EMSGSIZE;
			audio_note_error(error);
			break;
		}
		rc = audio_read_at(NULL, sample.offset, read_buf, sample.size);
		if (rc != 0) {
			if (!audio_is_cancelled()) {
				error = rc;
				audio_note_error(rc);
			}
			break;
		}
		int64_t sample_start_us = track_pts_us(&track_info, sample.pts);

		if (edit_end_us > 0 && sample_start_us >= edit_end_us) {
			break;
		}
		uint32_t decoded = 0;
		uint32_t before = k_cycle_get_32();

		rc = aac_decoder_decode(&decoder, read_buf, sample.size, pcm_buf, &decoded);
		uint32_t decode_us = k_cyc_to_us_floor32(k_cycle_get_32() - before);
		k_spinlock_key_t key = k_spin_lock(&stream_lock);

		stream.aac_frames++;
		stream.decode_us += decode_us;
		k_spin_unlock(&stream_lock, key);
		if (rc != 0) {
			if (!audio_is_cancelled()) {
				error = rc;
				audio_note_error(rc);
			}
			break;
		}
		if (decoded == 0U || decoded > AAC_DECODER_FRAME_SAMPLES) {
			index++;
			continue;
		}
		uint32_t valid = decoded;

		if (sample.duration > 0U && track_info.timescale > 0U) {
			uint64_t num = (uint64_t)sample.duration * sample_rate;
			uint64_t count =
				(num + track_info.timescale - 1U) / track_info.timescale;

			if (count < valid) {
				valid = (uint32_t)count;
			}
		}
		if (edit_end_us > 0) {
			int64_t remain_us = edit_end_us - sample_start_us;
			uint64_t max_samples =
				((uint64_t)remain_us * sample_rate + 999999ULL) / 1000000ULL;

			if (max_samples < valid) {
				valid = (uint32_t)max_samples;
			}
		}
		if (valid == 0U) {
			index++;
			continue;
		}
		uint32_t skip = 0U;
		int64_t out_start_us = sample_start_us;

		if (sample_start_us < segment_start_us) {
			int64_t delta_us = segment_start_us - sample_start_us;
			uint64_t skip64 =
				((uint64_t)delta_us * sample_rate + 999999ULL) / 1000000ULL;

			if (skip64 >= valid) {
				index++;
				continue;
			}
			skip = (uint32_t)skip64;
			out_start_us +=
				(int64_t)(((uint64_t)skip * 1000000ULL) / sample_rate);
		}
		if (out_start_us > cursor_us) {
			int64_t gap_us = out_start_us - cursor_us;

			if (gap_us > 10LL * 1000000LL) {
				error = -EBADMSG;
				audio_note_error(error);
				break;
			}
			uint64_t gap_samples =
				((uint64_t)gap_us * sample_rate) / 1000000ULL;

			if (gap_samples > 0U) {
				size_t gap_bytes = (size_t)gap_samples * channels * 2U;

				rc = emit_silence(gap_bytes);
				if (rc != 0) {
					if (rc != -ECANCELED && !audio_is_cancelled()) {
						error = rc;
						audio_note_error(rc);
					}
					break;
				}
				cursor_us = out_start_us;
			}
		}
		uint32_t frames = valid - skip;
		const uint8_t *pcm = (const uint8_t *)(pcm_buf + (size_t)skip * channels);
		size_t bytes = (size_t)frames * channels * 2U;

		rc = emit_bytes(pcm, bytes);
		if (rc != 0) {
			if (rc != -ECANCELED && !audio_is_cancelled()) {
				error = rc;
				audio_note_error(rc);
			}
			break;
		}
		cursor_us = out_start_us +
			    (int64_t)(((uint64_t)frames * 1000000ULL) / sample_rate);
		index++;
	}

	if (error == 0 && !audio_is_cancelled() && audio_shared_error() == 0) {
		int rc = ring_write_final(pending_buf, pending_len);

		if (rc == -ECANCELED) {
			/* ring_write_final already published ring_eof. */
		} else if (rc != 0) {
			audio_note_error(rc);
			ring_mark_eof();
		}
	} else {
		ring_mark_eof();
	}
}

int audio_stream_start(const char *path, uint64_t file_size, unsigned int id,
		       int64_t start_us)
{
	if (path == NULL || file_size == 0U) {
		return -EINVAL;
	}
	ring_reset();
	k_spinlock_key_t key = k_spin_lock(&stream_lock);

	memset(&stream, 0, sizeof(stream));
	stream.block_samples = AAC_DECODER_FRAME_SAMPLES;
	k_spin_unlock(&stream_lock, key);

	source_size = file_size;
	source_pos = UINT64_MAX;
	start_media_us = start_us < 0 ? 0 : start_us;

	int rc = video_file_open(&audio_file, path);

	if (rc != 0) {
		goto fail;
	}
	audio_file_open = true;

	int count = mp4_open(&audio_demux, audio_read_at, NULL, file_size);

	if (count < 0) {
		rc = count;
		goto fail;
	}
	if (id >= (unsigned int)count) {
		rc = -EINVAL;
		goto fail;
	}
	const struct mp4_track *track = mp4_track_get(&audio_demux, id);
	uint32_t rate;
	uint32_t channels;

	rc = configure_aac(track, &rate, &channels);
	if (rc != 0) {
		goto fail;
	}
	track_info = *track;
	track_id = id;

	int64_t edit_start_us = track_edit_start_us(&track_info);
	int64_t edit_end_us = track_edit_end_us(&track_info);
	int64_t offset_us = start_media_us - edit_start_us;
	int64_t delta_ticks = media_signed_us_to_ticks(offset_us, track_info.timescale);

	if (delta_ticks > 0 && delta_ticks > INT64_MAX - track_info.edit_media_time) {
		rc = -EOVERFLOW;
		goto fail;
	}
	int64_t raw_target = track_info.edit_media_time + delta_ticks;

	if (raw_target < 0) {
		raw_target = 0;
	}
	uint32_t index = track_info.samples;

	if ((uint64_t)raw_target < track_info.duration) {
		rc = mp4_seek_sync(&audio_demux, id, (uint64_t)raw_target, &index);
		if (rc == -ERANGE) {
			index = track_info.samples;
			rc = 0;
		}
		if (rc != 0) {
			goto fail;
		}
	}
	first_index = index;

	uint32_t block_bytes = AAC_DECODER_FRAME_SAMPLES * channels * 2U;
	int64_t duration_us = edit_end_us - edit_start_us;

	if (duration_us < 0) {
		duration_us = 0;
	}
	key = k_spin_lock(&stream_lock);
	stream.sample_rate = rate;
	stream.channels = channels;
	stream.block_bytes = block_bytes;
	stream.prefill_bytes =
		MIN(AUDIO_RING_BYTES / 2U, AUDIO_PREFILL_BLOCKS * block_bytes);
	stream.duration_ms = (uint32_t)(duration_us / 1000LL);
	stream.aac_frames = 0U;
	stream.decode_us = 0U;
	k_spin_unlock(&stream_lock, key);

	k_thread_create(&audio_thread, audio_stack, K_THREAD_STACK_SIZEOF(audio_stack),
			audio_worker, NULL, NULL, NULL, AUDIO_THREAD_PRIO, 0, K_NO_WAIT);
	worker_started = true;
	return 0;

fail:
	audio_stream_stop();
	return rc;
}

int audio_stream_wait_prefill(void)
{
	for (;;) {
		if (audio_is_cancelled()) {
			return -ECANCELED;
		}
		int err = audio_shared_error();

		if (err != 0) {
			return err;
		}
		if (atomic_get(&prefill_done) != 0) {
			return 0;
		}
		if (ring_is_eof()) {
			return audio_shared_error();
		}
		if (k_sem_take(&prefill_sem, K_MSEC(20)) == 0) {
			err = audio_shared_error();
			if (err != 0) {
				return err;
			}
			if (atomic_get(&prefill_done) != 0 || ring_is_eof()) {
				return 0;
			}
		}
	}
}

bool audio_stream_take_block(uint8_t *dst, uint32_t bytes)
{
	return ring_take_block(dst, bytes);
}

bool audio_stream_has_data(void)
{
	return ring_has_data();
}

bool audio_stream_is_eof(void)
{
	return ring_is_eof();
}

void audio_stream_get_info(struct audio_stream_info *info)
{
	k_spinlock_key_t key = k_spin_lock(&stream_lock);

	info->sample_rate = stream.sample_rate;
	info->channels = stream.channels;
	info->block_samples = stream.block_samples;
	info->block_bytes = stream.block_bytes;
	info->duration_ms = stream.duration_ms;
	k_spin_unlock(&stream_lock, key);
}

void audio_stream_get_stats(struct audio_stream_stats *stats)
{
	memset(stats, 0, sizeof(*stats));
	k_spinlock_key_t key = k_spin_lock(&stream_lock);

	stats->sample_rate = stream.sample_rate;
	stats->channels = stream.channels;
	stats->aac_frames = stream.aac_frames;
	stats->decode_us = stream.decode_us;
	stats->duration_ms = stream.duration_ms;
	k_spin_unlock(&stream_lock, key);
}

void audio_stream_wake(void)
{
	k_sem_give(&prefill_sem);
}

void audio_stream_stop(void)
{
	k_sem_give(&prefill_sem);
	k_sem_give(&space_sem);
	if (worker_started) {
		k_thread_join(&audio_thread, K_FOREVER);
		worker_started = false;
	}
	if (audio_file_open) {
		(void)video_file_close(&audio_file);
		audio_file_open = false;
	}
	pending_len = 0U;
	source_pos = UINT64_MAX;
	ring_reset();
	k_spinlock_key_t key = k_spin_lock(&stream_lock);

	memset(&stream, 0, sizeof(stream));
	k_spin_unlock(&stream_lock, key);
}

#endif /* VIDEO_AUDIO_DEVICE */
