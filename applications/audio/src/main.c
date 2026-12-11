/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel audio application acceptance.  Two independent modes share the
 * standard Zephyr audio codec API but exercise different DMA paths:
 *
 *   music    - DAC playback only, one NDMA channel, generated melody blocks;
 *   loopback - ADC capture and DAC playback simultaneously, two NDMA
 *              channels with a software ring between the RX and TX callbacks.
 *
 * The application deliberately does not use LVGL or the display.
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/audio/codec.h>
#include <zephyr/device.h>
#include <zephyr/drivers/audio/suniv_codec.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "app_watchdog.h"

#define MUSIC_BLOCK_SIZE  4096U
#define MUSIC_RATE        48000U
#define MUSIC_CHANNELS    2U
#define MUSIC_AMPLITUDE   7000

#define LOOP_BLOCK_SIZE   1024U
#define LOOP_RATE         16000U
#define LOOP_CHANNELS     1U
#define LOOP_RING_BLOCKS  4U
#define LOOP_RING_SIZE    (LOOP_BLOCK_SIZE * LOOP_RING_BLOCKS)

static const struct device *const codec = DEVICE_DT_GET(DT_NODELABEL(codec));

static uint8_t tx_block[MUSIC_BLOCK_SIZE] __aligned(32);
static uint8_t loop_ring[LOOP_RING_SIZE] __aligned(32);
static uint32_t loop_rd;
static uint32_t loop_wr;
static atomic_t active;
static atomic_t busy;
static atomic_t rx_blocks;
static atomic_t rx_peak;
static atomic_t rx_nonzero;
static atomic_t tx_blocks;
static atomic_t tx_drops;
static atomic_t loop_underruns;
static atomic_t loop_overruns;

static const int16_t sine32[32] = {
	0, 6393, 12539, 18204, 23170, 27245, 30273, 32137,
	32767, 32137, 30273, 27245, 23170, 18204, 12539, 6393,
	0, -6393, -12539, -18204, -23170, -27245, -30273, -32137,
	-32767, -32137, -30273, -27245, -23170, -18204, -12539, -6393,
};

struct music_note {
	uint16_t freq_hz;
	uint16_t duration_ms;
};

/* A short looping melody; the note frequency is the actual audio content. */
static const struct music_note melody[] = {
	{ 262, 220 }, { 294, 220 }, { 330, 220 }, { 392, 220 },
	{ 440, 300 }, { 392, 220 }, { 330, 220 }, { 294, 220 },
	{ 262, 300 }, { 330, 220 }, { 392, 220 }, { 523, 400 },
};

static size_t melody_index;
static uint32_t melody_frames_left;
static uint32_t music_phase;
static uint32_t music_step;

static void print_stats(void)
{
	struct suniv_codec_stats stats;

	if (suniv_codec_get_stats(codec, &stats) != 0) {
		printk("codec stats unavailable\n");
		return;
	}
	printk("audio: tx_blocks=%u rx_blocks=%u tx_underruns=%u tx_overruns=%u "
	       "rx_overruns=%u tx_errors=%u rx_errors=%u rx_peak=%d rx_nonzero=%d "
	       "app_tx=%d app_tx_drops=%d loop_underruns=%d loop_overruns=%d\n",
	       stats.tx_blocks, stats.rx_blocks, stats.tx_underruns,
	       stats.tx_overruns, stats.rx_overruns, stats.tx_errors, stats.rx_errors,
	       (int)atomic_get(&rx_peak), (int)atomic_get(&rx_nonzero),
	       (int)atomic_get(&tx_blocks),
	       (int)atomic_get(&tx_drops), (int)atomic_get(&loop_underruns),
	       (int)atomic_get(&loop_overruns));
}

static void music_fill_block(uint8_t *buf, size_t len)
{
	int16_t *samples = (int16_t *)buf;
	size_t frames = len / (sizeof(int16_t) * MUSIC_CHANNELS);

	for (size_t i = 0U; i < frames; i++) {
		if (melody_frames_left == 0U) {
			const struct music_note *note = &melody[melody_index];

			melody_index = (melody_index + 1U) % ARRAY_SIZE(melody);
			music_step = (uint32_t)(((uint64_t)note->freq_hz << 32) /
					       MUSIC_RATE);
			melody_frames_left = ((uint32_t)note->duration_ms * MUSIC_RATE) / 1000U;
			music_phase = 0U;
		}
		int16_t sample = (int16_t)(((int32_t)sine32[(music_phase >> 27) & 31U] *
					    MUSIC_AMPLITUDE) / 32767);

		for (uint32_t ch = 0U; ch < MUSIC_CHANNELS; ch++) {
			samples[i * MUSIC_CHANNELS + ch] = sample;
		}
		music_phase += music_step;
		melody_frames_left--;
	}
}

static void music_tx_done(const struct device *dev, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	if (!atomic_get(&active)) {
		return;
	}
	music_fill_block(tx_block, MUSIC_BLOCK_SIZE);
	if (audio_codec_write(codec, tx_block, MUSIC_BLOCK_SIZE) == 0) {
		atomic_inc(&tx_blocks);
	} else {
		atomic_inc(&tx_drops);
	}
}

static void loop_rx_done(const struct device *dev, uint8_t *buf, uint32_t len,
			 void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	if (len != LOOP_BLOCK_SIZE) {
		atomic_inc(&loop_overruns);
		return;
	}

	const int16_t *samples = (const int16_t *)buf;
	int16_t peak = 0;
	uint32_t nonzero = 0U;

	for (uint32_t i = 0U; i < len / sizeof(int16_t); i++) {
		int16_t value = samples[i] < 0 ? -samples[i] : samples[i];

		if (value != 0) {
			nonzero++;
		}
		if (value > peak) {
			peak = value;
		}
	}
	atomic_set(&rx_peak, peak);
	atomic_add(&rx_nonzero, nonzero);

	if ((loop_wr - loop_rd) > (LOOP_RING_SIZE - LOOP_BLOCK_SIZE)) {
		atomic_inc(&loop_overruns);
		return;
	}
	for (size_t i = 0U; i < LOOP_BLOCK_SIZE; i++) {
		loop_ring[(loop_wr + i) % LOOP_RING_SIZE] = buf[i];
	}
	loop_wr += LOOP_BLOCK_SIZE;
	atomic_inc(&rx_blocks);
}

static void loop_tx_done(const struct device *dev, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	if (!atomic_get(&active)) {
		return;
	}

	if ((loop_wr - loop_rd) >= LOOP_BLOCK_SIZE) {
		for (size_t i = 0U; i < LOOP_BLOCK_SIZE; i++) {
			tx_block[i] = loop_ring[(loop_rd + i) % LOOP_RING_SIZE];
		}
		loop_rd += LOOP_BLOCK_SIZE;
	} else {
		memset(tx_block, 0, LOOP_BLOCK_SIZE);
		atomic_inc(&loop_underruns);
	}

	if (audio_codec_write(codec, tx_block, LOOP_BLOCK_SIZE) == 0) {
		atomic_inc(&tx_blocks);
	} else {
		atomic_inc(&tx_drops);
	}
}

static int configure(audio_route_t route, uint32_t rate, uint8_t channels,
		     size_t block_size)
{
	struct audio_codec_cfg cfg = {
		.dai_type = AUDIO_DAI_TYPE_INVALID,
		.dai_route = route,
		.dai_cfg.pcm = {
			.dir = route == AUDIO_ROUTE_PLAYBACK ? AUDIO_DAI_DIR_TX :
			       route == AUDIO_ROUTE_CAPTURE ? AUDIO_DAI_DIR_RX :
			       AUDIO_DAI_DIR_TXRX,
			.pcm_width = AUDIO_PCM_WIDTH_16_BITS,
			.channels = channels,
			.block_size = block_size,
			.samplerate = (audio_pcm_rate_t)rate,
		},
	};

	return audio_codec_configure(codec, &cfg);
}

static int start_music(uint32_t duration_ms)
{
	int ret;

	ret = configure(AUDIO_ROUTE_PLAYBACK, MUSIC_RATE, MUSIC_CHANNELS,
			MUSIC_BLOCK_SIZE);
	if (ret != 0) {
		return ret;
	}
	ret = audio_codec_register_done_callback(codec, music_tx_done, NULL, NULL, NULL);
	if (ret != 0) {
		return ret;
	}
	audio_codec_start_output(codec);
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_TX);
	if (ret != 0) {
		audio_codec_stop_output(codec);
		return ret;
	}

	melody_index = 0U;
	melody_frames_left = 0U;
	music_phase = 0U;
	music_step = 0U;
	atomic_set(&tx_blocks, 0);
	atomic_set(&tx_drops, 0);
	atomic_set(&active, 1);
	/* Keep two blocks queued: the driver starts the next block before it
	 * invokes the completion callback, so a single block would underrun
	 * on every completion.
	 */
	for (uint32_t i = 0U; i < 2U; i++) {
		music_fill_block(tx_block, MUSIC_BLOCK_SIZE);
		ret = audio_codec_write(codec, tx_block, MUSIC_BLOCK_SIZE);
		if (ret != 0) {
			atomic_set(&active, 0);
			(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TX);
			audio_codec_stop_output(codec);
			return ret;
		}
		atomic_inc(&tx_blocks);
	}

	k_msleep(duration_ms);
	atomic_set(&active, 0);
	(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TX);
	audio_codec_stop_output(codec);
	print_stats();
	return 0;
}

static int start_loopback(uint32_t duration_ms)
{
	int ret;

	ret = configure(AUDIO_ROUTE_PLAYBACK_CAPTURE, LOOP_RATE, LOOP_CHANNELS,
			LOOP_BLOCK_SIZE);
	if (ret != 0) {
		return ret;
	}
	ret = audio_codec_register_done_callback(codec, loop_tx_done, NULL,
						 loop_rx_done, NULL);
	if (ret != 0) {
		return ret;
	}

	loop_rd = 0U;
	loop_wr = 0U;
	atomic_set(&rx_blocks, 0);
	atomic_set(&rx_peak, 0);
	atomic_set(&rx_nonzero, 0);
	atomic_set(&tx_blocks, 0);
	atomic_set(&tx_drops, 0);
	atomic_set(&loop_underruns, 0);
	atomic_set(&loop_overruns, 0);

	audio_codec_start_output(codec);

	/* Start capture first, then wait for two blocks so both TX slots can be
	 * primed before playback starts. */
	ret = audio_codec_start(codec, AUDIO_DAI_DIR_RX);
	if (ret != 0) {
		(void)audio_codec_stop(codec, AUDIO_DAI_DIR_RX);
		audio_codec_stop_output(codec);
		return ret;
	}
	for (uint32_t i = 0U; i < 500U && atomic_get(&rx_blocks) < 2; i++) {
		k_msleep(1);
	}
	if (atomic_get(&rx_blocks) < 2) {
		(void)audio_codec_stop(codec, AUDIO_DAI_DIR_RX);
		audio_codec_stop_output(codec);
		return -ETIMEDOUT;
	}

	ret = audio_codec_start(codec, AUDIO_DAI_DIR_TX);
	if (ret != 0) {
		(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TXRX);
		audio_codec_stop_output(codec);
		return ret;
	}

	/* Prime both TX DMA slots with captured blocks. */
	atomic_set(&active, 1);
	for (uint32_t i = 0U; i < 2U; i++) {
		if ((loop_wr - loop_rd) >= LOOP_BLOCK_SIZE) {
			for (size_t j = 0U; j < LOOP_BLOCK_SIZE; j++) {
				tx_block[j] = loop_ring[(loop_rd + j) % LOOP_RING_SIZE];
			}
			loop_rd += LOOP_BLOCK_SIZE;
		} else {
			memset(tx_block, 0, LOOP_BLOCK_SIZE);
		}
		ret = audio_codec_write(codec, tx_block, LOOP_BLOCK_SIZE);
		if (ret != 0) {
			atomic_set(&active, 0);
			(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TXRX);
			audio_codec_stop_output(codec);
			return ret;
		}
		atomic_inc(&tx_blocks);
	}

	k_msleep(duration_ms);
	atomic_set(&active, 0);
	(void)audio_codec_stop(codec, AUDIO_DAI_DIR_TXRX);
	audio_codec_stop_output(codec);
	print_stats();
	return 0;
}

static int cmd_music(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long ms;
	int ret;

	if (argc != 2U) {
		shell_error(sh, "usage: audio_app music <ms>");
		return -EINVAL;
	}
	ms = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || ms < 200UL || ms > 60000UL) {
		shell_error(sh, "invalid duration");
		return -EINVAL;
	}
	if (atomic_cas(&busy, 0, 1) == false) {
		shell_error(sh, "audio is busy");
		return -EBUSY;
	}
	shell_print(sh, "music playback: %lu ms, 48 kHz stereo", ms);
	ret = start_music((uint32_t)ms);
	atomic_set(&busy, 0);
	if (ret != 0) {
		shell_error(sh, "music failed: %d", ret);
		return ret;
	}
	return 0;
}

static int cmd_loopback(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long ms;
	int ret;

	if (argc != 2U) {
		shell_error(sh, "usage: audio_app loopback <ms>");
		return -EINVAL;
	}
	ms = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || ms < 500UL || ms > 60000UL) {
		shell_error(sh, "invalid duration");
		return -EINVAL;
	}
	if (atomic_cas(&busy, 0, 1) == false) {
		shell_error(sh, "audio is busy");
		return -EBUSY;
	}
	shell_print(sh, "microphone -> speaker loopback: %lu ms, 16 kHz mono", ms);
	ret = start_loopback((uint32_t)ms);
	atomic_set(&busy, 0);
	if (ret != 0) {
		shell_error(sh, "loopback failed: %d", ret);
		return ret;
	}
	return 0;
}

static int cmd_stats(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "busy=%d app_tx=%d app_tx_drops=%d rx_blocks=%d "
		    "rx_peak=%d rx_nonzero=%d loop_underruns=%d loop_overruns=%d",
		    (int)atomic_get(&busy), (int)atomic_get(&tx_blocks),
		    (int)atomic_get(&tx_drops), (int)atomic_get(&rx_blocks),
		    (int)atomic_get(&rx_peak), (int)atomic_get(&rx_nonzero),
		    (int)atomic_get(&loop_underruns), (int)atomic_get(&loop_overruns));
	struct suniv_codec_stats stats;

	if (suniv_codec_get_stats(codec, &stats) == 0) {
		shell_print(sh, "driver: tx=%u rx=%u tx_underrun=%u tx_overrun=%u "
			    "rx_overrun=%u tx_err=%u rx_err=%u",
			    stats.tx_blocks, stats.rx_blocks, stats.tx_underruns,
			    stats.tx_overruns, stats.rx_overruns, stats.tx_errors,
			    stats.rx_errors);
	}
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(audio_app_cmds,
	SHELL_CMD_ARG(music, NULL, "Play built-in melody: music <ms>",
		      cmd_music, 2, 0),
	SHELL_CMD_ARG(loopback, NULL, "MIC -> speaker: loopback <ms>",
		      cmd_loopback, 2, 0),
	SHELL_CMD(stats, NULL, "Show DMA/error counters", cmd_stats),
	SHELL_SUBCMD_SET_END
);

SHELL_CMD_REGISTER(audio_app, &audio_app_cmds,
		   "Evlers Reel audio playback/loopback acceptance", NULL);

int main(void)
{
	printk("Evlers Reel audio application: music playback and MIC->speaker loopback\n");
	printk("Commands: audio_app music <ms> | loopback <ms> | stats\n");

	if (!device_is_ready(codec)) {
		printk("audio codec is not ready\n");
	}

	app_watchdog_run();
	return 0;
}
