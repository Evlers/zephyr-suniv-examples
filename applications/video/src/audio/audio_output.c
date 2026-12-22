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

/* Only the callback touches the event queue without io_lock. A slot mirrors
 * one codec DMA descriptor. Zero samples means pause or starvation silence.
 */
struct tx_event {
	uint32_t generation;
	uint32_t cycle;
};

struct clock_point {
	uint32_t cycle;
	int64_t base_us;
	uint32_t span_us;
};

static const struct device *const codec_dev = DEVICE_DT_GET(DT_NODELABEL(codec));
static K_MUTEX_DEFINE(io_lock);
K_MSGQ_DEFINE(tx_events, sizeof(struct tx_event), 4, 4);
static atomic_t active_gen;
static uint32_t generation;
static uint8_t tx_block[AUDIO_MAX_BLOCK] __aligned(32);
static struct {
	struct audio_stream_info fmt;
	uint32_t samples[2];
	uint32_t head, count;
	uint32_t completed, underruns;
	uint64_t played;
	int64_t last_progress_ms;
	int64_t finish_ms, extra_us;
	int16_t left, right;
	bool configured, finished, pause, muted, frozen, eof;
	struct clock_point history[4];
	uint32_t points;
} st;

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

/* Save the current DMA interval so a VSYNC sampled just before a callback
 * can still be placed in the previous interval.
 */
static void clock_edge(uint32_t cycle)
{
	uint32_t n = st.count ? st.samples[st.head] : 0U;
	struct clock_point *p = &st.history[st.points++ % ARRAY_SIZE(st.history)];

	p->cycle = cycle;
	p->base_us = st.played * 1000000ULL / st.fmt.sample_rate;
	p->span_us = (uint64_t)n * 1000000ULL / st.fmt.sample_rate;
	st.last_progress_ms = k_uptime_get();
}

static int fill_slot(void)
{
	uint32_t bytes = st.fmt.block_bytes;
	uint32_t channels = st.fmt.channels;
	uint32_t fade = st.fmt.sample_rate / 1000U;
	uint32_t valid = 0;

	if (st.eof || st.count >= ARRAY_SIZE(st.samples)) {
		return 0;
	}
	if (!st.pause) {
		valid = audio_stream_take_block(tx_block, bytes, &st.eof);
		if (!valid && st.eof) {
			return 0;
		}
	}
	if (valid) {
		if (st.muted) {
			fade_in_block(tx_block, valid, channels, fade);
		}
		block_last_samples(tx_block, bytes, channels, &st.left, &st.right);
	} else {
		if (!st.pause) {
			st.underruns++;
		}
		fade_out_block(tx_block, bytes, channels, fade, st.left, st.right);
		st.left = st.right = 0;
	}
	st.muted = !valid;
	int rc = audio_codec_write(codec_dev, tx_block, bytes);

	if (!rc) {
		st.samples[(st.head + st.count) % 2U] = valid / (channels * 2U);
		st.count++;
	}
	return rc;
}

static void refill(struct k_work *work)
{
	struct tx_event event;

	ARG_UNUSED(work);
	while (!k_msgq_get(&tx_events, &event, K_NO_WAIT)) {
		k_mutex_lock(&io_lock, K_FOREVER);
		if (event.generation == (uint32_t)atomic_get(&active_gen) &&
		    !audio_is_cancelled() && !audio_shared_error() && st.count) {
			st.played += st.samples[st.head];
			if (st.samples[st.head]) {
				st.completed++;
			}
			st.head ^= 1U;
			st.count--;
			int rc = fill_slot();

			clock_edge(event.cycle);
			if (rc) {
				audio_note_error(rc);
			} else if (!st.count && st.eof) {
				st.finished = true;
				st.finish_ms = k_uptime_get();
			}
		}
		k_mutex_unlock(&io_lock);
	}
}

static K_WORK_DEFINE(refill_work, refill);

static void audio_tx_done(const struct device *dev, void *user_data)
{
	struct tx_event event = {(uint32_t)(uintptr_t)user_data, k_cycle_get_32()};

	ARG_UNUSED(dev);
	if (event.generation != (uint32_t)atomic_get(&active_gen)) {
		return;
	}
	if (k_msgq_put(&tx_events, &event, K_NO_WAIT) || k_work_submit(&refill_work) < 0) {
		audio_note_error(-EIO);
	}
}

static void codec_error(const struct device *dev, uint32_t errors)
{
	ARG_UNUSED(dev);
	if (errors && atomic_get(&active_gen)) {
		audio_note_error(-EIO);
	}
}

bool audio_output_device_ready(void)
{
	return device_is_ready(codec_dev);
}

int audio_output_configure(const struct audio_stream_info *info)
{
	if (!info || !info->sample_rate || !info->channels || !info->block_bytes ||
	    info->block_bytes > sizeof(tx_block)) {
		return -EINVAL;
	}
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = AUDIO_ROUTE_PLAYBACK,
	};

	cfg.dai_cfg.pcm.dir = AUDIO_DAI_DIR_TX;
	cfg.dai_cfg.pcm.pcm_width = AUDIO_PCM_WIDTH_16_BITS;
	cfg.dai_cfg.pcm.channels = info->channels;
	cfg.dai_cfg.pcm.block_size = info->block_bytes;
	cfg.dai_cfg.pcm.samplerate = (audio_pcm_rate_t)info->sample_rate;
	k_mutex_lock(&io_lock, K_FOREVER);
	int rc = audio_codec_configure(codec_dev, &cfg);

	if (!rc) {
		st.fmt = *info;
		st.configured = true;
	}
	k_mutex_unlock(&io_lock);
	return rc;
}

int audio_output_begin(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	int rc = audio_shared_error();

	if (rc || audio_is_cancelled() || !st.configured || atomic_get(&active_gen)) {
		rc = rc ? rc : (audio_is_cancelled() ? -ECANCELED : -EINVAL);
		goto out;
	}
	if (audio_stream_is_eof() && !audio_stream_has_data()) {
		st.finished = true;
		goto out;
	}
	if (!++generation) {
		generation++;
	}
	rc = audio_codec_register_error_callback(codec_dev, codec_error);
	if (rc && rc != -ENOSYS && rc != -ENOTSUP) {
		goto out;
	}
	rc = audio_codec_register_done_callback(codec_dev, audio_tx_done,
						(void *)(uintptr_t)generation, NULL, NULL);
	if (rc) {
		goto out;
	}
	audio_codec_start_output(codec_dev);
	atomic_set(&active_gen, generation);
	rc = audio_codec_start(codec_dev, AUDIO_DAI_DIR_TX);
	if (!rc) {
		rc = fill_slot();
	}
	if (!rc) {
		clock_edge(k_cycle_get_32());
		rc = fill_slot();
	}
out:
	if (rc) {
		atomic_clear(&active_gen);
		audio_note_error(rc);
	}
	k_mutex_unlock(&io_lock);
	return rc;
}

bool audio_output_active(void)
{
	return atomic_get(&active_gen) != 0;
}

bool audio_output_finished(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	bool finished = st.finished;

	k_mutex_unlock(&io_lock);
	return finished;
}

void audio_output_check_progress(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	if (audio_output_active() && st.count && !st.finished) {
		uint32_t timeout =
			100U + DIV_ROUND_UP(st.fmt.block_samples * 4000U, st.fmt.sample_rate);

		if (k_uptime_get() - st.last_progress_ms > timeout) {
			audio_note_error(-ETIMEDOUT);
		}
	}
	k_mutex_unlock(&io_lock);
}

int64_t audio_output_at(uint32_t cycle)
{
	int64_t us = 0;

	k_mutex_lock(&io_lock, K_FOREVER);
	uint32_t age = k_cycle_get_32() - cycle;

	if (st.finished && st.points) {
		int64_t extra = st.extra_us;

		if (!st.frozen) {
			extra += (k_uptime_get() - st.finish_ms) * 1000LL;
		}
		us = st.played * 1000000ULL / st.fmt.sample_rate;
		us += extra - k_cyc_to_us_floor32(age);
	} else {
		for (uint32_t i = 0; i < MIN(st.points, ARRAY_SIZE(st.history)); i++) {
			const struct clock_point *p =
				&st.history[(st.points - 1U - i) % ARRAY_SIZE(st.history)];
			int32_t delta = (int32_t)(cycle - p->cycle);

			if (delta >= 0) {
				us = p->base_us + MIN(k_cyc_to_us_floor32(delta), p->span_us);
				break;
			}
		}
	}
	k_mutex_unlock(&io_lock);
	return MAX(us, 0LL);
}

void audio_output_set_paused(bool paused)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	st.pause = paused;
	k_mutex_unlock(&io_lock);
}

bool audio_output_pause_settled(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	bool settled = st.pause && (!st.count || (!st.samples[st.head] &&
						  (st.count == 1 || !st.samples[st.head ^ 1U])));

	k_mutex_unlock(&io_lock);
	return settled;
}

void audio_output_commit_pause(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	if (st.finished && st.pause && !st.frozen) {
		st.extra_us += (k_uptime_get() - st.finish_ms) * 1000LL;
		st.frozen = true;
	}
	k_mutex_unlock(&io_lock);
}

void audio_output_resume(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	if (st.frozen && !st.pause) {
		st.finish_ms = k_uptime_get();
		st.frozen = false;
	}
	k_mutex_unlock(&io_lock);
}

void audio_output_get_stats(struct audio_output_stats *stats)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	stats->dma_blocks = st.completed;
	stats->underruns = st.underruns;
	stats->active = audio_output_active();
	stats->finished = st.finished;
	k_mutex_unlock(&io_lock);
}

void audio_output_stop(void)
{
	k_mutex_lock(&io_lock, K_FOREVER);
	atomic_clear(&active_gen);
	if (st.configured) {
		(void)audio_codec_register_done_callback(codec_dev, NULL, NULL, NULL, NULL);
		(void)audio_codec_register_error_callback(codec_dev, NULL);
		(void)audio_codec_stop(codec_dev, AUDIO_DAI_DIR_TX);
		audio_codec_stop_output(codec_dev);
	}
	k_msgq_purge(&tx_events);
	memset(&st, 0, sizeof(st));
	k_mutex_unlock(&io_lock);
}

#endif /* VIDEO_AUDIO_DEVICE */
