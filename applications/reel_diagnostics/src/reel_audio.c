/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Audio backend: internal codec, NDMA playback through the standard audio
 * codec API.  The tone test is synchronous and always stops the stream and the
 * speaker amplifier before returning.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/audio/codec.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/audio/suniv_codec.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/sys/util.h>

#include "reel_backend.h"
#include "reel_internal.h"

#if IS_ENABLED(CONFIG_AUDIO_CODEC) && IS_ENABLED(CONFIG_CODEC_SUNIV) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(codec), okay)
#define REEL_HAS_AUDIO 1

#define TONE_RATE 48000U
#define TONE_CHANNELS 2U
#define TONE_BLOCK_SIZE 2048U
#define TONE_AMPLITUDE 5000

static const struct device *const codec = DEVICE_DT_GET(DT_NODELABEL(codec));
static uint8_t tone_block[TONE_BLOCK_SIZE] __aligned(32);
static atomic_t tone_active;
static uint32_t tone_step;
static uint32_t tone_phase;

static const int16_t sine32[32] = {
	0, 6393, 12539, 18204, 23170, 27245, 30273, 32137,
	32767, 32137, 30273, 27245, 23170, 18204, 12539, 6393,
	0, -6393, -12539, -18204, -23170, -27245, -30273, -32137,
	-32767, -32137, -30273, -27245, -23170, -18204, -12539, -6393,
};

static void fill_tone_block(uint8_t *buf, size_t len)
{
	int16_t *samples = (int16_t *)buf;
	size_t frames = len / (sizeof(int16_t) * TONE_CHANNELS);

	for (size_t i = 0U; i < frames; i++) {
		int16_t sample = (int16_t)(((int32_t)sine32[(tone_phase >> 27) & 31U] *
					    TONE_AMPLITUDE) / 32767);

		for (uint32_t ch = 0U; ch < TONE_CHANNELS; ch++) {
			samples[i * TONE_CHANNELS + ch] = sample;
		}
		tone_phase += tone_step;
	}
}

static void tone_tx_done(const struct device *dev, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	if (!atomic_get(&tone_active)) {
		return;
	}

	fill_tone_block(tone_block, sizeof(tone_block));
	(void)audio_codec_write(codec, tone_block, sizeof(tone_block));
}

/* Use the audio acceptance sample's 16 kHz mono RX -> TX pipeline. */
#define LOOP_BLOCK 1024U
#define LOOP_RING_BLOCKS 4U
#define LOOP_STALL_MS 250

RING_BUF_DECLARE(loop_buffer, LOOP_RING_BLOCKS * LOOP_BLOCK);
K_MUTEX_DEFINE(loop_lock);
static int16_t loop_tx[LOOP_BLOCK / sizeof(int16_t)] __aligned(32);
static bool loop_capturing;
static bool loop_playing;
static atomic_t loop_peak;
static atomic_t loop_max_rx_peak;
static atomic_t loop_max_tx_peak;
static atomic_t loop_error;
static atomic_t loop_forwarded;
static atomic_t loop_rx_blocks;
static atomic_t loop_tx_blocks;

static uint32_t pcm_peak(const int16_t *samples, size_t count)
{
	uint32_t peak = 0U;

	for (size_t i = 0; i < count; ++i) {
		int32_t sample = samples[i];

		peak = MAX(peak, (uint32_t)(sample < 0 ? -sample : sample));
	}
	return peak;
}

static void loop_rx_done(const struct device *dev, uint8_t *buf, uint32_t len, void *user)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user);

	k_mutex_lock(&loop_lock, K_FOREVER);
	if (loop_capturing) {
		if (len != LOOP_BLOCK) {
			atomic_set(&loop_error, -EIO);
		} else {
			uint32_t peak = pcm_peak((const int16_t *)buf,
						 LOOP_BLOCK / sizeof(int16_t));

			atomic_set(&loop_peak, peak);
			atomic_set(&loop_max_rx_peak, MAX(peak, (uint32_t)atomic_get(&loop_max_rx_peak)));
			if (ring_buf_space_get(&loop_buffer) >= LOOP_BLOCK) {
				(void)ring_buf_put(&loop_buffer, buf, LOOP_BLOCK);
			}
			atomic_inc(&loop_rx_blocks);
		}
	}
	k_mutex_unlock(&loop_lock);
}

static int16_t loop_playback_sample(int16_t input)
{
	const int32_t ceiling = CONFIG_REEL_AUDIO_LOOP_PEAK_LIMIT;
	const int32_t knee = ceiling / 2;
	int32_t amplified = (int32_t)input * CONFIG_REEL_AUDIO_LOOP_GAIN;
	int32_t magnitude = amplified < 0 ? -amplified : amplified;

	/* Compress only the part above the knee so a transient cannot
	 * attenuate the other samples in the DMA block.
	 */
	if (magnitude > knee) {
		magnitude = MIN(knee + (magnitude - knee) / 4, ceiling);
	}
	return (int16_t)(amplified < 0 ? -magnitude : magnitude);
}

static int loop_submit(const struct device *dev)
{
	bool captured = ring_buf_size_get(&loop_buffer) >= LOOP_BLOCK;
	uint32_t peak = 0;
	int ret;

	if (captured) {
		(void)ring_buf_get(&loop_buffer, (uint8_t *)loop_tx, LOOP_BLOCK);
		for (size_t i = 0; i < ARRAY_SIZE(loop_tx); ++i) {
			int32_t sample = loop_playback_sample(loop_tx[i]);

			loop_tx[i] = (int16_t)sample;
			peak = MAX(peak, (uint32_t)(sample < 0 ? -sample : sample));
		}
	} else {
		memset(loop_tx, 0, sizeof(loop_tx));
	}
	ret = audio_codec_write(dev, (uint8_t *)loop_tx, LOOP_BLOCK);
	if (!ret && captured) {
		atomic_set(&loop_max_tx_peak, MAX(peak, (uint32_t)atomic_get(&loop_max_tx_peak)));
		atomic_inc(&loop_forwarded);
	}
	return ret;
}

static void loop_tx_done(const struct device *dev, void *user)
{
	ARG_UNUSED(user);

	k_mutex_lock(&loop_lock, K_FOREVER);
	if (loop_playing) {
		int ret = loop_submit(dev);

		if (ret) {
			atomic_set(&loop_error, ret);
		} else {
			atomic_inc(&loop_tx_blocks);
		}
	}
	k_mutex_unlock(&loop_lock);
}

#endif /* REEL_HAS_AUDIO */

void reel_cap_audio(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "audio" };

#if REEL_HAS_AUDIO
	if (!device_is_ready(codec)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "audio codec device not ready";
		cap->device = codec->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = codec->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_CODEC_SUNIV not enabled";
#endif
}

int reel_audio_get_info(struct reel_audio_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

#if REEL_HAS_AUDIO
	struct suniv_codec_stats stats;

	out->codec_ready = device_is_ready(codec);
	if (!out->codec_ready) {
		return -ENODEV;
	}

	if (suniv_codec_get_stats(codec, &stats) != 0) {
		return -ENODEV;
	}

	out->running = stats.tx_running || stats.rx_running;
	out->tx_blocks = stats.tx_blocks;
	out->rx_blocks = stats.rx_blocks;
	out->tx_errors = stats.tx_errors;
	out->rx_errors = stats.rx_errors;
	out->loop_rx_peak = (uint16_t)atomic_get(&loop_max_rx_peak);
	out->loop_tx_peak = (uint16_t)atomic_get(&loop_max_tx_peak);

	return 0;
#else
	*out = (struct reel_audio_info){0};
	return -ENOTSUP;
#endif
}

int reel_audio_tone_controlled(uint16_t freq_hz, uint32_t duration_ms, uint8_t level,
			       bool (*stop)(void *), void *user)
{
#if REEL_HAS_AUDIO
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = AUDIO_ROUTE_PLAYBACK,
		.dai_cfg.pcm = {
			.dir = AUDIO_DAI_DIR_TX,
			.pcm_width = AUDIO_PCM_WIDTH_16_BITS,
			.channels = TONE_CHANNELS,
			.block_size = TONE_BLOCK_SIZE,
			.samplerate = AUDIO_PCM_RATE_48K,
		},
	};
	int ret;

	if (freq_hz < 100U || freq_hz > 4000U ||
	    duration_ms < 100U || duration_ms > 2000U || level > 100U) {
		return -EINVAL;
	}
	if (!device_is_ready(codec)) {
		return -ENODEV;
	}

	if (k_mutex_lock(&reel_dma_busy_lock, K_NO_WAIT) != 0) {
		return -EBUSY;
	}

	ret = audio_codec_configure(codec, &cfg);
	if (ret != 0) {
		goto unlock;
	}

	audio_property_value_t volume = { .vol = level };

	ret = audio_codec_set_property(codec, AUDIO_PROPERTY_OUTPUT_VOLUME, AUDIO_CHANNEL_ALL, volume);
	if (ret != 0) {
		goto unlock;
	}

	ret = audio_codec_register_done_callback(codec, tone_tx_done, NULL,
						  NULL, NULL);
	if (ret != 0) {
		goto unlock;
	}

	tone_step = (uint32_t)(((uint64_t)freq_hz << 32) / TONE_RATE);
	tone_phase = 0U;
	atomic_set(&tone_active, 1);

	audio_codec_start_output(codec);
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_TX);
	if (ret != 0) {
		atomic_set(&tone_active, 0);
		audio_codec_stop_output(codec);
		goto unlock;
	}

	/* start_output() enables the speaker amplifier; prime two blocks so
	 * the first completion callback has a queued successor. */
	for (uint32_t i = 0U; i < 2U; i++) {
		fill_tone_block(tone_block, sizeof(tone_block));
		ret = audio_codec_write(codec, tone_block, sizeof(tone_block));
		if (ret != 0) {
			atomic_set(&tone_active, 0);
			(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TX);
			audio_codec_stop_output(codec);
			goto unlock;
		}
	}

	int64_t deadline = k_uptime_get() + duration_ms;

	while (!(stop && stop(user))) {
		int64_t remaining = deadline - k_uptime_get();

		if (remaining <= 0) {
			break;
		}
		k_msleep(stop ? MIN(remaining, 20) : remaining);
	}

	atomic_set(&tone_active, 0);
	(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TX);
	audio_codec_stop_output(codec);
	ret = 0;

unlock:
	k_mutex_unlock(&reel_dma_busy_lock);
	return ret;
#else
	ARG_UNUSED(freq_hz);
	ARG_UNUSED(duration_ms);
	ARG_UNUSED(level);
	ARG_UNUSED(stop);
	ARG_UNUSED(user);
	return -ENOTSUP;
#endif
}

int reel_audio_tone(uint16_t freq_hz, uint32_t duration_ms)
{
	return reel_audio_tone_controlled(freq_hz, duration_ms, CONFIG_REEL_AUDIO_DEFAULT_VOLUME,
					  NULL, NULL);
}

int reel_audio_loopback(uint32_t duration_ms, uint8_t level, bool (*stop)(void *),
			void (*progress)(uint8_t peak, void *), void *user)
{
#if REEL_HAS_AUDIO
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = AUDIO_ROUTE_PLAYBACK_CAPTURE,
		.dai_cfg.pcm = {
			.dir = AUDIO_DAI_DIR_TXRX,
			.pcm_width = AUDIO_PCM_WIDTH_16_BITS,
			.channels = 1,
			.block_size = LOOP_BLOCK,
			.samplerate = AUDIO_PCM_RATE_16K,
		},
	};
	audio_property_value_t volume = { .vol = MIN(level, CONFIG_REEL_AUDIO_LOOP_MAX_VOLUME) };
	int ret;
	int64_t deadline;
	int64_t last_report = 0;
	int64_t last_rx;
	int64_t last_tx;
	atomic_val_t rx_blocks;
	atomic_val_t tx_blocks = 0;
	bool output_started = false;

	if (duration_ms < 500U || duration_ms > 10000U || level > 100U) {
		return -EINVAL;
	}
	if (!device_is_ready(codec)) {
		return -ENODEV;
	}
	if (k_mutex_lock(&reel_dma_busy_lock, K_NO_WAIT) != 0) {
		return -EBUSY;
	}
	ret = audio_codec_configure(codec, &cfg);
	if (!ret) {
		ret = audio_codec_set_property(codec, AUDIO_PROPERTY_OUTPUT_VOLUME,
					       AUDIO_CHANNEL_ALL, volume);
	}
	if (!ret) {
		ret = audio_codec_register_done_callback(codec, loop_tx_done, NULL, loop_rx_done, NULL);
	}
	if (ret) {
		goto unlock;
	}
	k_mutex_lock(&loop_lock, K_FOREVER);
	ring_buf_reset(&loop_buffer);
	atomic_clear(&loop_peak);
	atomic_clear(&loop_max_rx_peak);
	atomic_clear(&loop_max_tx_peak);
	atomic_clear(&loop_error);
	atomic_clear(&loop_forwarded);
	atomic_clear(&loop_rx_blocks);
	atomic_clear(&loop_tx_blocks);
	loop_capturing = true;
	k_mutex_unlock(&loop_lock);

	/* Stabilize the analog output while the first capture blocks are queued,
	 * using the same bring-up sequence as the standalone audio sample.
	 */
	audio_codec_start_output(codec);
	output_started = true;
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_RX);
	if (ret) {
		goto stop_streams;
	}
	deadline = k_uptime_get() + 500;
	while (atomic_get(&loop_rx_blocks) < 2) {
		if (stop && stop(user)) {
			ret = -ECANCELED;
			goto stop_streams;
		}
		ret = atomic_get(&loop_error);
		if (ret || k_uptime_get() >= deadline) {
			ret = ret ? ret : -ETIMEDOUT;
			goto stop_streams;
		}
		k_msleep(5);
	}
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_TX);
	if (ret) {
		goto stop_streams;
	}
	/* Prime both DMA slots before the completion callback takes over. */
	k_mutex_lock(&loop_lock, K_FOREVER);
	ret = loop_submit(codec);
	if (!ret) {
		ret = loop_submit(codec);
	}
	loop_playing = ret == 0;
	k_mutex_unlock(&loop_lock);
	if (ret) {
		goto stop_streams;
	}
	rx_blocks = atomic_get(&loop_rx_blocks);
	last_rx = k_uptime_get();
	last_tx = last_rx;
	deadline = last_rx + duration_ms;
	while (!ret) {
		int64_t now = k_uptime_get();

		if (stop && stop(user)) {
			ret = -ECANCELED;
			break;
		}
		ret = atomic_get(&loop_error);
		if (ret) {
			break;
		}
		atomic_val_t rx = atomic_get(&loop_rx_blocks);
		atomic_val_t tx = atomic_get(&loop_tx_blocks);

		if (rx != rx_blocks) {
			rx_blocks = rx;
			last_rx = now;
		}
		if (tx != tx_blocks) {
			tx_blocks = tx;
			last_tx = now;
		}
		if (now - last_rx >= LOOP_STALL_MS || now - last_tx >= LOOP_STALL_MS) {
			ret = -ETIMEDOUT;
			break;
		}
		if (now >= deadline) {
			break;
		}
		if (progress && now - last_report >= 120) {
			progress((uint8_t)(atomic_get(&loop_peak) * 100 / 32768), user);
			last_report = now;
		}
		k_msleep(20);
	}
	if (!ret && atomic_get(&loop_forwarded) <= 2) {
		ret = -EIO;
	}

stop_streams:
	k_mutex_lock(&loop_lock, K_FOREVER);
	loop_capturing = false;
	loop_playing = false;
	k_mutex_unlock(&loop_lock);
	if (output_started) {
		audio_codec_stop_output(codec);
	}
	(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TXRX);
	(void)audio_codec_register_done_callback(codec, NULL, NULL, NULL, NULL);
unlock:
	k_mutex_unlock(&reel_dma_busy_lock);
	return ret;
#else
	ARG_UNUSED(duration_ms);
	ARG_UNUSED(level);
	ARG_UNUSED(stop);
	ARG_UNUSED(progress);
	ARG_UNUSED(user);
	return -ENOTSUP;
#endif
}

int reel_quick_audio(const char **detail)
{
#if REEL_HAS_AUDIO
	if (!device_is_ready(codec)) {
		*detail = "audio codec device not ready";
		return -ENODEV;
	}

	/* Readiness is checked; playback would drive the amplifier without an
	 * operator able to confirm sound, so the self-test skips it. */
	*detail = "codec ready; playback not exercised by self-test";
	return -ENOTSUP;
#else
	*detail = "CONFIG_CODEC_SUNIV not enabled";
	return -ENOTSUP;
#endif
}
