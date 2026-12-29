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
#include <zephyr/media/audio/codecs/aac.h>
#include <zephyr/media/container/mp4.h>
#include <zephyr/media/container/mp4_timeline.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/sys/util.h>

#include "audio_internal.h"
#include "audio_stream.h"
#include "video_file.h"

#if VIDEO_AUDIO_DEVICE

#define AUDIO_RING_BYTES     65536U
#define AUDIO_PENDING_BYTES  AUDIO_MAX_BLOCK
#define AUDIO_THREAD_STACK   8192
#define AUDIO_THREAD_PRIO    6

struct audio_stream_state {
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t block_samples;
	uint32_t block_bytes;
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

RING_BUF_DECLARE(pcm_ring, AUDIO_RING_BYTES);
static bool ring_eof;

static uint8_t read_buf[AUDIO_MAX_AAC_BYTES] __aligned(32);
#if PLAYBACK_BITS == 16
static int16_t pcm_buf[AAC_DECODER_PCM16_SAMPLES] __aligned(32);
#else
static uint8_t pcm_buf[AUDIO_MAX_BLOCK] __aligned(32);
static struct pcm_converter converter;
#endif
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
	bool has_data = !ring_buf_is_empty(&pcm_ring);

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

	ring_buf_reset(&pcm_ring);
	ring_eof = false;
	k_spin_unlock(&ring_lock, key);
	atomic_clear(&prefill_done);
	k_sem_reset(&prefill_sem);
	k_sem_reset(&space_sem);
}

/* Start the media clock only once the producer would block on the next
 * full DMA block. Otherwise the high-priority decoder competes with the
 * first video frames while still building its initial reserve. Short tracks
 * wake the waiter at EOF regardless of the amount already buffered.
 */
static void signal_prefill_if_ready(uint32_t used)
{
	if (!atomic_get(&prefill_done) && AUDIO_RING_BYTES - used < stream.block_bytes) {
		atomic_set(&prefill_done, 1);
		k_sem_give(&prefill_sem);
	}
}

/* Publish the last bytes and EOF atomically, even for an exact block boundary. */
static int ring_write(const uint8_t *block, uint32_t bytes, bool final)
{
	while (!audio_is_cancelled()) {
		k_spinlock_key_t key = k_spin_lock(&ring_lock);

		if (ring_buf_space_get(&pcm_ring) >= bytes) {
			uint32_t n = bytes ? ring_buf_put(&pcm_ring, block, bytes) : 0U;
			uint32_t used = ring_buf_size_get(&pcm_ring);

			ring_eof = final;
			k_spin_unlock(&ring_lock, key);
			if (n != bytes) {
				return -EIO;
			}
			signal_prefill_if_ready(used);
			if (final) {
				k_sem_give(&prefill_sem);
			} else if (used >= 2U * bytes && used + bytes <= AUDIO_RING_BYTES &&
				   atomic_get(&prefill_done)) {
				/* After an I/O stall the higher-priority AAC worker can
				 * monopolize the CPU for an entire ring refill. Once both
				 * DMA slots have a reserve, let video run between packets.
				 * A full ring already blocks on the space semaphore.
				 */
				k_sleep(K_TICKS(1));
			}
			return 0;
		}
		k_spin_unlock(&ring_lock, key);
		k_sem_take(&space_sem, K_MSEC(20));
	}
	return -ECANCELED;
}

uint32_t audio_stream_take_block(uint8_t *dst, uint32_t bytes, bool *eof)
{
	k_spinlock_key_t key = k_spin_lock(&ring_lock);
	uint32_t used = ring_buf_size_get(&pcm_ring);
	uint32_t n = 0;

	if (used >= bytes || ring_eof) {
		n = ring_buf_get(&pcm_ring, dst, MIN(bytes, used));
	}
	*eof = ring_eof && n == used;
	k_spin_unlock(&ring_lock, key);
	if (n) {
		memset(dst + n, 0, bytes - n);
		k_sem_give(&space_sem);
	}
	return n;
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
			int rc = ring_write(pending_buf, block_bytes, false);

			if (rc != 0) {
				return rc;
			}
			pending_len = 0U;
		}
	}
	return 0;
}

static int emit_silence(uint64_t bytes)
{
	while (bytes > 0U) {
		size_t chunk = MIN(bytes, (uint64_t)sizeof(silence_block));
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
#if PLAYBACK_BITS != 16
	struct pcm_stream_format in = {
		.sample_rate = rate,
		.channels = channels,
		.format = PCM_S24_3LE,
	};
	struct pcm_stream_format out = playback_format(rate, channels);

	rc = pcm_converter_init(&converter, &in, &out, PCM_MAP_AUTO);
	if (rc) {
		return rc;
	}
#endif
	*rate_out = rate;
	*channels_out = channels;
	return 0;
}

int audio_stream_validate(const struct mp4_track *track)
{
	uint32_t rate;
	uint32_t channels;

	int rc = media_validate_time(track);

	return rc ? rc : configure_aac(track, &rate, &channels);
}

static int decode_pcm(size_t size, uint32_t *frames)
{
#if PLAYBACK_BITS == 16
	return aac_decoder_decode(&decoder, read_buf, size, pcm_buf, frames);
#else
	const uint8_t *packed;
	int rc = aac_decoder_decode_pcm24(&decoder, read_buf, size, &packed, frames);

	if (rc) {
		return rc;
	}
	const void *src[] = {packed};
	void *dst[] = {pcm_buf};

	return pcm_convert_frames(&converter, src, *frames, dst, AAC_DECODER_FRAME_SAMPLES);
#endif
}

static void audio_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	const uint32_t sample_rate = stream.sample_rate;
	const uint32_t channels = stream.channels;
	const int64_t edit = media_rescale(track_info.edit_start, track_info.movie_timescale,
					    sample_rate);
	const int64_t end = media_rescale(track_edit_end_us(&track_info), 1000000, sample_rate);
	const int64_t start = media_rescale(start_media_us, 1000000, sample_rate);
	int64_t cursor = start;
	uint32_t index = first_index;

	if (index && index < track_info.samples) {
		index--;
	}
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
		if (sample.pts < -((int64_t)UINT32_MAX) ||
		    sample.pts > (int64_t)track_info.duration + UINT32_MAX) {
			error = -EOVERFLOW;
			audio_note_error(error);
			break;
		}
		int64_t pos = edit + media_rescale(sample.pts - track_info.edit_media_time,
						    track_info.timescale, sample_rate);

		if (pos >= end) {
			break;
		}
		uint32_t decoded = 0;
		uint32_t before = k_cycle_get_32();

		rc = decode_pcm(sample.size, &decoded);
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
		/* Decode one predecessor for overlap-add, but never play it. */
		if (index + 1U == first_index) {
			index++;
			continue;
		}
		struct pcm_slice slice = pcm_slice_at(pos, decoded, sample.duration,
						      track_info.timescale, sample_rate,
						      cursor, edit, end);
		if (!slice.frames) {
			index++;
			continue;
		}
		if (slice.gap) {
			rc = emit_silence(slice.gap * channels * PLAYBACK_BYTES);
			if (rc) {
				error = rc;
				break;
			}
		}
		uint32_t skip = slice.skip;
		uint32_t frames = slice.frames;
		const uint8_t *pcm = (const uint8_t *)pcm_buf + (size_t)skip * channels * PLAYBACK_BYTES;
		size_t bytes = (size_t)frames * channels * PLAYBACK_BYTES;

		rc = emit_bytes(pcm, bytes);
		if (rc != 0) {
			if (rc != -ECANCELED && !audio_is_cancelled()) {
				error = rc;
				audio_note_error(rc);
			}
			break;
		}
		cursor += slice.gap + frames;
		index++;
	}

	if (!error && !audio_is_cancelled() && !audio_shared_error()) {
		error = ring_write(pending_buf, pending_len, true);
	}
	if (error || audio_is_cancelled() || audio_shared_error()) {
		if (error && !audio_is_cancelled()) {
			audio_note_error(error);
		}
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

	rc = audio_stream_validate(track);
	rate = aac_decoder_sample_rate(&decoder);
	channels = aac_decoder_channels(&decoder);
	if (rc != 0) {
		goto fail;
	}
	track_info = *track;
	track_id = id;

	int64_t edit_start_us = track_edit_start_us(&track_info);
	int64_t edit_end_us = track_edit_end_us(&track_info);
	int64_t offset_us = MAX(start_media_us - edit_start_us, 0LL);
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

	if (start_media_us < edit_end_us && (uint64_t)raw_target < track_info.duration) {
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

	uint32_t block_bytes = AAC_DECODER_FRAME_SAMPLES * channels * PLAYBACK_BYTES;
	int64_t duration_us = edit_end_us - edit_start_us;

	if (duration_us < 0) {
		duration_us = 0;
	}
	key = k_spin_lock(&stream_lock);
	stream.sample_rate = rate;
	stream.channels = channels;
	stream.block_bytes = block_bytes;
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
