/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/audio/codec.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/audio/suniv_codec.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/sys/util.h>

#include "pcm_output.h"
#include "playback_pcm.h"

#define BLOCK_BYTES 4096U
#define BLOCK_COUNT CONFIG_AUDIO_PLAYER_PCM_BLOCKS
#define DMA_SLOTS 2U

static const struct device *const codec = DEVICE_DT_GET(DT_NODELABEL(codec));
static uint8_t storage[BLOCK_COUNT * BLOCK_BYTES] __aligned(32);
static uint8_t silence[BLOCK_BYTES] __aligned(32);
static struct ring_buf pcm = RING_BUF_INIT(storage, sizeof(storage));
static K_MUTEX_DEFINE(tx_lock);
static K_CONDVAR_DEFINE(progress);

BUILD_ASSERT(sizeof(storage) <= RING_BUFFER_MAX_SIZE);
BUILD_ASSERT(BLOCK_COUNT >= DMA_SLOTS);

/* tx_lock protects session changes, the two DMA slots and ring publication.
 * Only the worker writes uncommitted PCM, without holding the lock during I/O.
 */
static uint32_t generation;
static struct {
	struct pcm_output_stats stats;
	int64_t started_ms;
	uint32_t initial_tx_errors;
	unsigned int outstanding;
	int error;
	bool have_error_baseline;
	bool started;
	bool cancelled;
	bool eof;
} tx;

static bool rate_supported(uint32_t sample_rate)
{
	switch (sample_rate) {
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
	case 176400:
	case 192000:
		return true;
	default:
		return false;
	}
}

bool pcm_output_ready(void)
{
	return device_is_ready(codec);
}

void pcm_output_reset(void)
{
	k_mutex_lock(&tx_lock, K_FOREVER);
	generation++;
	memset(&tx, 0, sizeof(tx));
	ring_buf_reset(&pcm);
	k_mutex_unlock(&tx_lock);
}

bool pcm_output_cancelled(void)
{
	bool cancelled;

	k_mutex_lock(&tx_lock, K_FOREVER);
	cancelled = tx.cancelled;
	k_mutex_unlock(&tx_lock);
	return cancelled;
}

void pcm_output_cancel(void)
{
	k_mutex_lock(&tx_lock, K_FOREVER);
	tx.cancelled = true;
	k_condvar_signal(&progress);
	k_mutex_unlock(&tx_lock);
}

void pcm_output_get_stats(struct pcm_output_stats *stats)
{
	k_mutex_lock(&tx_lock, K_FOREVER);
	*stats = tx.stats;
	k_mutex_unlock(&tx_lock);
}

int pcm_output_get_codec_stats(struct suniv_codec_stats *stats)
{
	return pcm_output_ready() ? suniv_codec_get_stats(codec, stats) : -ENODEV;
}

static void record_error(int ret)
{
	if (ret != 0 && tx.error == 0) {
		tx.error = ret;
	}
}

static void submit_block(bool priming)
{
	uint8_t *block;
	bool available = ring_buf_get_ptr(&pcm, &block, 0) >= BLOCK_BYTES;
	int ret;

	if (!available) {
		if (!priming && tx.eof) {
			tx.stats.finished = tx.outstanding == 0U;
			return;
		}
		if (!priming) {
			tx.stats.underruns++;
		}
		block = silence;
	}

	/* The Suniv codec copies the data into its own DMA slot on success. */
	ret = audio_codec_write(codec, block, BLOCK_BYTES);
	if (ret != 0) {
		tx.stats.drops++;
		record_error(ret);
		return;
	}
	if (available) {
		ring_buf_consume(&pcm, BLOCK_BYTES);
	}
	tx.outstanding++;
	tx.stats.blocks++;
}

/* Both callbacks run on the codec workqueue after it drops the driver lock. */
static void tx_done(const struct device *dev, void *token)
{
	ARG_UNUSED(dev);

	k_mutex_lock(&tx_lock, K_FOREVER);
	if (tx.started && generation == (uint32_t)(uintptr_t)token &&
	    tx.outstanding != 0U && !tx.cancelled && !tx.error) {
		tx.outstanding--;
		submit_block(false);
		k_condvar_signal(&progress);
	}
	k_mutex_unlock(&tx_lock);
}

/* The error callback has no stream token. Suniv counts a DMA failure before
 * dispatching it. A second priming write can restart TX while that callback
 * waits for tx_lock, so running alone cannot identify a stale notification.
 */
static bool stale_tx_error(const struct device *dev)
{
	struct suniv_codec_stats status;

	return tx.have_error_baseline && suniv_codec_get_stats(dev, &status) == 0 &&
	       status.tx_running && status.tx_errors == tx.initial_tx_errors;
}

static void tx_error(const struct device *dev, uint32_t errors)
{
	if (!(errors & SUNIV_CODEC_ERROR_TX_DMA)) {
		return;
	}

	k_mutex_lock(&tx_lock, K_FOREVER);
	if (tx.started && !tx.cancelled && !tx.stats.finished && !stale_tx_error(dev)) {
		record_error(-EIO);
		k_condvar_signal(&progress);
	}
	k_mutex_unlock(&tx_lock);
}

static int start_codec(uint32_t rate, uint8_t channels)
{
	struct suniv_codec_stats status;
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = AUDIO_ROUTE_PLAYBACK,
		.dai_cfg.pcm = {
			.dir = AUDIO_DAI_DIR_TX,
			.pcm_width = (audio_pcm_width_t)PLAYBACK_BITS,
			.channels = channels,
			.block_size = BLOCK_BYTES,
			.samplerate = (audio_pcm_rate_t)rate,
		},
	};
	int ret = audio_codec_configure(codec, &cfg);

	if (ret != 0) {
		return ret;
	}
	ret = audio_codec_register_error_callback(codec, tx_error);
	if (ret != 0) {
		return ret;
	}
	ret = audio_codec_register_done_callback(codec, tx_done,
						 (void *)(uintptr_t)generation, NULL, NULL);
	if (ret != 0) {
		(void)audio_codec_register_error_callback(codec, NULL);
		return ret;
	}
	audio_codec_start_output(codec);
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_TX);
	if (ret != 0) {
		audio_codec_stop_output(codec);
		(void)audio_codec_register_done_callback(codec, NULL, NULL, NULL, NULL);
		(void)audio_codec_register_error_callback(codec, NULL);
		return ret;
	}

	tx.have_error_baseline = suniv_codec_get_stats(codec, &status) == 0;
	if (tx.have_error_baseline) {
		tx.initial_tx_errors = status.tx_errors;
	}
	tx.started = true;
	tx.started_ms = k_uptime_get();
	for (unsigned int i = 0; i < DMA_SLOTS && !tx.error; i++) {
		submit_block(true);
	}
	return tx.error;
}

static void stop_codec(void)
{
	tx.started = false;
	if (tx.stats.finished && !tx.error) {
		/* Allow the DAC FIFO to drain after the last DMA completion. */
		k_msleep(5);
	}
	record_error(audio_codec_stop(codec, AUDIO_DAI_DIR_TX));
	audio_codec_stop_output(codec);
	record_error(audio_codec_register_done_callback(codec, NULL, NULL, NULL, NULL));
	record_error(audio_codec_register_error_callback(codec, NULL));
	tx.stats.elapsed_ms = k_uptime_get() - tx.started_ms;
}

/* Return with tx_lock held. All ring accesses advance by a whole block, so
 * the contiguous range is always large enough when space is available.
 */
static void produce_block(pcm_fill_fn fill, void *context)
{
	uint8_t *block;
	bool last = false;
	int ret;

	if (ring_buf_put_ptr(&pcm, &block, 0) < BLOCK_BYTES) {
		record_error(-EIO);
		return;
	}
	k_mutex_unlock(&tx_lock);
	ret = fill(context, block, BLOCK_BYTES, &last);
	k_mutex_lock(&tx_lock, K_FOREVER);
	if (tx.cancelled && ret == -ECANCELED) {
		return;
	}
	if (ret != 0) {
		record_error(ret);
		return;
	}
	ring_buf_commit(&pcm, BLOCK_BYTES);
	tx.eof = last;
}

int pcm_output_play(uint32_t rate, uint8_t channels, pcm_fill_fn fill, void *context)
{
	uint32_t block_ms;
	int ret;

	if (fill == NULL) {
		return -EINVAL;
	}
	if (!pcm_output_ready()) {
		return -ENODEV;
	}
	if (!rate_supported(rate) || (channels != 1U && channels != 2U)) {
		return -ENOTSUP;
	}
	block_ms = DIV_ROUND_UP(BLOCK_BYTES * 1000U, rate * channels * PLAYBACK_BYTES);

	k_mutex_lock(&tx_lock, K_FOREVER);
	while (!tx.error && !tx.cancelled && !tx.stats.finished) {
		if (!tx.eof && !ring_buf_is_full(&pcm)) {
			produce_block(fill, context);
		} else if (!tx.started) {
			/* Start only after prefill, including files shorter than two slots. */
			record_error(start_codec(rate, channels));
		} else {
			ret = k_condvar_wait(&progress, &tx_lock, K_MSEC(4U * block_ms + 1000U));
			if (ret != 0 && !tx.cancelled && !tx.stats.finished) {
				record_error(ret == -EAGAIN ? -ETIMEDOUT : ret);
			}
		}
	}
	if (tx.started) {
		stop_codec();
	}
	ret = tx.error;
	k_mutex_unlock(&tx_lock);
	return ret;
}
