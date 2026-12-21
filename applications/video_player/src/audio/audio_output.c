/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Codec DAC DMA output, pause silence and audio master clock.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/audio/codec.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "audio_internal.h"
#include "audio_output.h"
#include "audio_stream.h"

#if VIDEO_AUDIO_DEVICE

#define AUDIO_BLOCK_QUEUE_LEN 4U

enum audio_block_kind {
	AUDIO_BLOCK_MEDIA,
	AUDIO_BLOCK_PAUSE,
};

struct audio_output_state {
	uint32_t generation;
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t block_samples;
	uint32_t block_bytes;
	uint32_t submitted_blocks;
	uint32_t completed_blocks;
	uint32_t last_done_cycle;
	uint32_t underruns;
	uint32_t fade_samples;
	int64_t finish_ms;
	uint64_t finished_extra_us;
	bool started;
	bool finished;
	bool clock_running;
	bool in_pause_silence;
	bool pause_requested;
	bool paused_stopped;
};

static const struct device *const codec_dev = DEVICE_DT_GET(DT_NODELABEL(codec));
static struct audio_output_state st;
static struct k_spinlock state_lock;
static K_MUTEX_DEFINE(io_lock);
static atomic_t audio_active_flag;
static atomic_t audio_paused_stopped;
static atomic_t current_gen;
static bool codec_configured;

static uint8_t block_queue[AUDIO_BLOCK_QUEUE_LEN];
static int16_t block_last[AUDIO_BLOCK_QUEUE_LEN][2];
static uint32_t block_head, block_tail, block_count;

static uint8_t tx_block[AUDIO_MAX_BLOCK] __aligned(32);

static bool block_queue_push_locked(uint8_t kind, int16_t left, int16_t right)
{
	if (block_count >= AUDIO_BLOCK_QUEUE_LEN) {
		return false;
	}
	block_queue[block_tail] = kind;
	block_last[block_tail][0] = left;
	block_last[block_tail][1] = right;
	block_tail = (block_tail + 1U) % AUDIO_BLOCK_QUEUE_LEN;
	block_count++;
	return true;
}

static void block_queue_reset_locked(void)
{
	block_head = 0U;
	block_tail = 0U;
	block_count = 0U;
}

static void block_last_samples(const uint8_t *block, uint32_t block_bytes, uint32_t channels,
			       int16_t *left, int16_t *right)
{
	uint32_t frames = block_bytes / (channels * 2U);
	const int16_t *pcm = (const int16_t *)block;

	if (channels == 1U) {
		*left = pcm[frames - 1U];
		*right = 0;
	} else {
		*left = pcm[(frames - 1U) * 2U];
		*right = pcm[(frames - 1U) * 2U + 1U];
	}
}

static void fade_out_block(uint8_t *block, uint32_t block_bytes, uint32_t channels,
			   uint32_t fade_samples, int16_t left, int16_t right)
{
	memset(block, 0, block_bytes);
	uint32_t frames = block_bytes / (channels * 2U);
	uint32_t fade = MIN(fade_samples, frames);
	int16_t *pcm = (int16_t *)block;

	if (fade <= 1U) {
		return;
	}
	int32_t denom = (int32_t)fade - 1;

	for (uint32_t i = 0U; i < fade; i++) {
		int32_t scale = denom - (int32_t)i;

		if (channels == 1U) {
			pcm[i] = (int16_t)(((int32_t)left * scale) / denom);
		} else {
			pcm[i * 2U] = (int16_t)(((int32_t)left * scale) / denom);
			pcm[i * 2U + 1U] = (int16_t)(((int32_t)right * scale) / denom);
		}
	}
}

static void fade_in_block(uint8_t *block, uint32_t block_bytes, uint32_t channels,
			  uint32_t fade_samples)
{
	uint32_t frames = block_bytes / (channels * 2U);
	uint32_t fade = MIN(fade_samples, frames);
	int16_t *pcm = (int16_t *)block;

	if (fade <= 1U) {
		return;
	}
	int32_t denom = (int32_t)fade - 1;

	for (uint32_t i = 0U; i < fade; i++) {
		int32_t scale = (int32_t)i;

		if (channels == 1U) {
			pcm[i] = (int16_t)(((int32_t)pcm[i] * scale) / denom);
		} else {
			int16_t l = pcm[i * 2U];
			int16_t r = pcm[i * 2U + 1U];

			pcm[i * 2U] = (int16_t)(((int32_t)l * scale) / denom);
			pcm[i * 2U + 1U] = (int16_t)(((int32_t)r * scale) / denom);
		}
	}
}

static void audio_tx_done(const struct device *dev, void *user_data)
{
	uint32_t gen = (uint32_t)(uintptr_t)user_data;

	if (!atomic_get(&audio_active_flag)) {
		return;
	}
	k_mutex_lock(&io_lock, K_FOREVER);
	if (!atomic_get(&audio_active_flag) || gen != (uint32_t)atomic_get(&current_gen) ||
	    audio_shared_error() != 0) {
		k_mutex_unlock(&io_lock);
		return;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (!st.started || st.generation != gen || block_count == 0U) {
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return;
	}
	uint8_t completed_kind = block_queue[block_head];
	int16_t completed_left = block_last[block_head][0];
	int16_t completed_right = block_last[block_head][1];

	block_head = (block_head + 1U) % AUDIO_BLOCK_QUEUE_LEN;
	block_count--;
	if (completed_kind == AUDIO_BLOCK_MEDIA) {
		st.completed_blocks++;
	}
	uint32_t block_bytes = st.block_bytes;

	k_spin_unlock(&state_lock, key);
	if (audio_is_cancelled()) {
		key = k_spin_lock(&state_lock);
		st.clock_running = false;
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return;
	}

	key = k_spin_lock(&state_lock);
	bool pause_requested = st.pause_requested;
	uint32_t in_flight_media = st.submitted_blocks - st.completed_blocks;

	k_spin_unlock(&state_lock, key);

	bool submit = false;
	uint8_t next_kind = AUDIO_BLOCK_MEDIA;

	if (pause_requested) {
		if (audio_stream_is_eof() && !audio_stream_has_data() && in_flight_media == 0U) {
			key = k_spin_lock(&state_lock);
			if (!st.finished) {
				st.finished = true;
				st.finish_ms = k_uptime_get();
			}
			st.clock_running = false;
			k_spin_unlock(&state_lock, key);
			k_mutex_unlock(&io_lock);
			return;
		}
		/* Keep the DAC and DMA running with silence while paused. */
		key = k_spin_lock(&state_lock);
		bool need_fade = !st.in_pause_silence;
		int16_t fade_left = 0;
		int16_t fade_right = 0;
		uint32_t fade_samples = st.fade_samples;
		uint32_t channels = st.channels;

		if (need_fade) {
			if (block_count > 0U) {
				if (block_queue[block_head] == AUDIO_BLOCK_MEDIA) {
					fade_left = block_last[block_head][0];
					fade_right = block_last[block_head][1];
				} else {
					need_fade = false;
				}
			} else if (completed_kind == AUDIO_BLOCK_MEDIA) {
				fade_left = completed_left;
				fade_right = completed_right;
			} else {
				need_fade = false;
			}
		}
		st.in_pause_silence = true;
		k_spin_unlock(&state_lock, key);
		if (need_fade) {
			fade_out_block(tx_block, block_bytes, channels, fade_samples, fade_left,
				       fade_right);
		} else {
			memset(tx_block, 0, block_bytes);
		}
		next_kind = AUDIO_BLOCK_PAUSE;
		submit = true;
	} else {
		bool have = audio_stream_take_block(tx_block, block_bytes);

		if (have) {
			key = k_spin_lock(&state_lock);
			bool fade_in = st.in_pause_silence;
			uint32_t fade_samples = st.fade_samples;
			uint32_t channels = st.channels;

			if (fade_in) {
				st.in_pause_silence = false;
			}
			k_spin_unlock(&state_lock, key);
			if (fade_in) {
				fade_in_block(tx_block, block_bytes, channels, fade_samples);
			}
		} else {
			if (audio_stream_is_eof()) {
				key = k_spin_lock(&state_lock);
				if (in_flight_media == 0U) {
					if (!st.finished) {
						st.finished = true;
						st.finish_ms = k_uptime_get();
					}
					st.clock_running = false;
					k_spin_unlock(&state_lock, key);
					k_mutex_unlock(&io_lock);
					return;
				}
				bool active_media = block_count > 0U &&
						    block_queue[block_head] == AUDIO_BLOCK_MEDIA;

				st.clock_running = active_media;
				if (active_media) {
					st.last_done_cycle = k_cycle_get_32();
				}
				k_spin_unlock(&state_lock, key);
				/* Let the remaining media blocks drain. */
				k_mutex_unlock(&io_lock);
				return;
			}
			/* Storage stalled: keep the media clock running with silence. */
			memset(tx_block, 0, block_bytes);
			key = k_spin_lock(&state_lock);
			st.underruns++;
			k_spin_unlock(&state_lock, key);
		}
		next_kind = AUDIO_BLOCK_MEDIA;
		submit = true;
	}
	if (submit) {
		int16_t last_left = 0;
		int16_t last_right = 0;

		if (next_kind == AUDIO_BLOCK_MEDIA) {
			key = k_spin_lock(&state_lock);
			uint32_t channels = st.channels;

			k_spin_unlock(&state_lock, key);
			block_last_samples(tx_block, block_bytes, channels, &last_left, &last_right);
		}
		int rc = audio_codec_write(dev, tx_block, block_bytes);

		if (rc != 0) {
			audio_note_error(rc);
			k_mutex_unlock(&io_lock);
			return;
		}
		key = k_spin_lock(&state_lock);
		if (next_kind == AUDIO_BLOCK_MEDIA) {
			st.submitted_blocks++;
		}
		if (!block_queue_push_locked(next_kind, last_left, last_right)) {
			if (next_kind == AUDIO_BLOCK_MEDIA) {
				st.submitted_blocks--;
			}
			audio_note_error(-EOVERFLOW);
		}
		k_spin_unlock(&state_lock, key);
	}
	key = k_spin_lock(&state_lock);
	bool active_media = block_count > 0U &&
			    block_queue[block_head] == AUDIO_BLOCK_MEDIA;

	st.clock_running = active_media;
	if (active_media) {
		st.last_done_cycle = k_cycle_get_32();
	}
	k_spin_unlock(&state_lock, key);
	k_mutex_unlock(&io_lock);
}

bool audio_output_device_ready(void)
{
	return device_is_ready(codec_dev);
}

int audio_output_configure(const struct audio_stream_info *info)
{
	if (info == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&io_lock, K_FOREVER);
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = AUDIO_ROUTE_PLAYBACK,
	};

	cfg.dai_cfg.pcm.dir = AUDIO_DAI_DIR_TX;
	cfg.dai_cfg.pcm.pcm_width = AUDIO_PCM_WIDTH_16_BITS;
	cfg.dai_cfg.pcm.channels = (uint8_t)info->channels;
	cfg.dai_cfg.pcm.block_size = info->block_bytes;
	cfg.dai_cfg.pcm.samplerate = (audio_pcm_rate_t)info->sample_rate;
	int rc = audio_codec_configure(codec_dev, &cfg);

	if (rc != 0) {
		k_mutex_unlock(&io_lock);
		return rc;
	}
	codec_configured = true;
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	st = (struct audio_output_state){
		.generation = st.generation + 1U,
		.sample_rate = info->sample_rate,
		.channels = info->channels,
		.block_samples = info->block_samples,
		.block_bytes = info->block_bytes,
		.fade_samples = CLAMP(info->sample_rate / 1000U, 16U, 64U),
		.finished = false,
	};
	if (st.generation == 0U) {
		st.generation = 1U;
	}
	uint32_t gen = st.generation;

	block_queue_reset_locked();
	atomic_clear(&audio_active_flag);
	atomic_clear(&audio_paused_stopped);
	atomic_set(&current_gen, gen);
	k_spin_unlock(&state_lock, key);
	k_mutex_unlock(&io_lock);
	return 0;
}

int audio_output_begin(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	int err = audio_shared_error();

	if (err != 0) {
		k_mutex_unlock(&io_lock);
		return err;
	}
	if (audio_is_cancelled()) {
		k_mutex_unlock(&io_lock);
		return -ECANCELED;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (st.started) {
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return -EALREADY;
	}
	uint32_t gen = st.generation;
	uint32_t block_bytes = st.block_bytes;

	st.paused_stopped = false;
	st.finished = false;
	st.clock_running = false;
	st.in_pause_silence = false;
	st.submitted_blocks = 0U;
	st.completed_blocks = 0U;
	st.last_done_cycle = k_cycle_get_32();
	block_queue_reset_locked();
	atomic_clear(&audio_paused_stopped);
	k_spin_unlock(&state_lock, key);

	int rc = audio_codec_register_done_callback(codec_dev, audio_tx_done,
						   (void *)(uintptr_t)gen, NULL, NULL);

	if (rc != 0) {
		k_mutex_unlock(&io_lock);
		return rc;
	}
	audio_codec_start_output(codec_dev);
	atomic_set(&audio_active_flag, 1);
	key = k_spin_lock(&state_lock);
	st.started = true;
	k_spin_unlock(&state_lock, key);

	rc = audio_codec_start(codec_dev, AUDIO_DAI_DIR_TX);
	if (rc != 0) {
		goto fail;
	}

	uint32_t submitted = 0U;

	for (uint32_t i = 0U; i < 2U; i++) {
		bool have = audio_stream_take_block(tx_block, block_bytes);

		if (!have) {
			if (audio_stream_is_eof()) {
				break;
			}
			memset(tx_block, 0, block_bytes);
			key = k_spin_lock(&state_lock);
			st.underruns++;
			k_spin_unlock(&state_lock, key);
		}
		int16_t last_left;
		int16_t last_right;

		block_last_samples(tx_block, block_bytes, st.channels, &last_left, &last_right);
		rc = audio_codec_write(codec_dev, tx_block, block_bytes);
		if (rc != 0) {
			goto fail;
		}
		key = k_spin_lock(&state_lock);
		st.submitted_blocks++;
		if (!block_queue_push_locked(AUDIO_BLOCK_MEDIA, last_left, last_right)) {
			st.submitted_blocks--;
			k_spin_unlock(&state_lock, key);
			rc = -EOVERFLOW;
			goto fail;
		}
		k_spin_unlock(&state_lock, key);
		submitted++;
	}
	if (submitted == 0U) {
		/* No PCM available (empty range or an error marker): report
		 * finished so the caller can fall back to the video clock.
		 */
		atomic_set(&current_gen, 0);
		atomic_clear(&audio_active_flag);
		key = k_spin_lock(&state_lock);
		st.started = false;
		st.finished = true;
		st.clock_running = false;
		st.finish_ms = k_uptime_get();
		block_queue_reset_locked();
		k_spin_unlock(&state_lock, key);
		(void)audio_codec_stop(codec_dev, AUDIO_DAI_DIR_TX);
		audio_codec_stop_output(codec_dev);
		(void)audio_codec_register_done_callback(codec_dev, NULL, NULL, NULL, NULL);
		k_mutex_unlock(&io_lock);
		return 0;
	}
	key = k_spin_lock(&state_lock);
	st.clock_running = true;
	st.last_done_cycle = k_cycle_get_32();
	k_spin_unlock(&state_lock, key);
	k_mutex_unlock(&io_lock);
	return 0;

fail:
	atomic_set(&current_gen, 0);
	atomic_clear(&audio_active_flag);
	key = k_spin_lock(&state_lock);
	st.started = false;
	st.clock_running = false;
	block_queue_reset_locked();
	k_spin_unlock(&state_lock, key);
	(void)audio_codec_stop(codec_dev, AUDIO_DAI_DIR_TX);
	audio_codec_stop_output(codec_dev);
	(void)audio_codec_register_done_callback(codec_dev, NULL, NULL, NULL, NULL);
	audio_note_error(rc);
	k_mutex_unlock(&io_lock);
	return rc;
}

bool audio_output_active(void)
{
	return atomic_get(&audio_active_flag) != 0;
}

bool audio_output_finished(void)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	bool finished = st.finished;

	k_spin_unlock(&state_lock, key);
	return finished;
}

int64_t audio_output_elapsed_us(void)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (!st.started) {
		k_spin_unlock(&state_lock, key);
		return 0;
	}
	uint32_t rate = st.sample_rate;
	uint32_t block_samples = st.block_samples;
	uint64_t completed_us =
		(uint64_t)st.completed_blocks * block_samples * 1000000ULL / rate;

	if (st.finished) {
		uint64_t extra = st.finished_extra_us;

		if (!st.paused_stopped) {
			int64_t now = k_uptime_get();

			if (now > st.finish_ms) {
				extra += (uint64_t)(now - st.finish_ms) * 1000ULL;
			}
		}
		k_spin_unlock(&state_lock, key);
		return (int64_t)(completed_us + extra);
	}
	uint32_t in_flight = st.submitted_blocks - st.completed_blocks;

	if (in_flight > 0U && st.clock_running) {
		uint32_t dt = k_cycle_get_32() - st.last_done_cycle;
		uint64_t est_us = k_cyc_to_us_floor32(dt);
		uint64_t max_us =
			(uint64_t)in_flight * block_samples * 1000000ULL / rate;

		if (est_us > max_us) {
			est_us = max_us;
		}
		completed_us += est_us;
	}
	k_spin_unlock(&state_lock, key);
	return (int64_t)completed_us;
}

void audio_output_set_paused(bool paused)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	st.pause_requested = paused;
	k_spin_unlock(&state_lock, key);
}

bool audio_output_pause_settled(void)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	bool settled = st.pause_requested &&
		       (st.finished || st.submitted_blocks == st.completed_blocks);

	k_spin_unlock(&state_lock, key);
	return settled;
}

void audio_output_commit_pause(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (!st.pause_requested || st.paused_stopped ||
	    (!st.finished && st.submitted_blocks != st.completed_blocks)) {
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return;
	}
	bool finished = st.finished;

	if (finished) {
		int64_t now = k_uptime_get();

		if (now > st.finish_ms) {
			st.finished_extra_us += (uint64_t)(now - st.finish_ms) * 1000ULL;
		}
		st.finish_ms = now;
		st.paused_stopped = true;
		atomic_set(&audio_paused_stopped, 1);
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return;
	}
	k_spin_unlock(&state_lock, key);

	key = k_spin_lock(&state_lock);
	st.paused_stopped = true;
	st.clock_running = false;
	atomic_set(&audio_paused_stopped, 1);
	k_spin_unlock(&state_lock, key);
	k_mutex_unlock(&io_lock);
}

void audio_output_resume(void)
{
	if (atomic_get(&audio_paused_stopped) == 0) {
		return;
	}
	k_mutex_lock(&io_lock, K_FOREVER);
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (!st.paused_stopped || st.pause_requested) {
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return;
	}
	if (st.finished) {
		st.finish_ms = k_uptime_get();
		st.paused_stopped = false;
		atomic_clear(&audio_paused_stopped);
		k_spin_unlock(&state_lock, key);
		k_mutex_unlock(&io_lock);
		return;
	}
	/* Pause silence keeps the codec DMA clock alive.  The next tx_done
	 * callback switches back to PCM blocks without reinitializing the DAC.
	 */
	st.paused_stopped = false;
	atomic_clear(&audio_paused_stopped);
	k_spin_unlock(&state_lock, key);
	k_mutex_unlock(&io_lock);
}

void audio_output_get_stats(struct audio_output_stats *stats)
{
	memset(stats, 0, sizeof(*stats));
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	stats->dma_blocks = st.completed_blocks;
	stats->underruns = st.underruns;
	stats->active = st.started && atomic_get(&audio_active_flag) != 0;
	stats->finished = st.finished;
	k_spin_unlock(&state_lock, key);
}

void audio_output_stop(void)
{
	atomic_clear(&audio_active_flag);
	atomic_set(&current_gen, 0);
	k_mutex_lock(&io_lock, K_FOREVER);
	if (codec_configured) {
		(void)audio_codec_register_done_callback(codec_dev, NULL, NULL, NULL, NULL);
		(void)audio_codec_stop(codec_dev, AUDIO_DAI_DIR_TX);
		audio_codec_stop_output(codec_dev);
		codec_configured = false;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	st.started = false;
	st.finished = false;
	st.clock_running = false;
	st.in_pause_silence = false;
	st.pause_requested = false;
	st.paused_stopped = false;
	st.submitted_blocks = 0U;
	st.completed_blocks = 0U;
	st.underruns = 0U;
	st.sample_rate = 0U;
	st.channels = 0U;
	st.block_samples = 0U;
	st.block_bytes = 0U;
	st.fade_samples = 0U;
	st.finish_ms = 0;
	st.finished_extra_us = 0U;
	block_queue_reset_locked();
	atomic_clear(&audio_paused_stopped);
	k_spin_unlock(&state_lock, key);
	k_mutex_unlock(&io_lock);
}

#endif /* VIDEO_AUDIO_DEVICE */
