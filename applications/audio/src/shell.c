/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/drivers/audio/suniv_codec.h>
#include <zephyr/shell/shell.h>

#include "formats.h"
#include "player.h"
#include "playback_pcm.h"

static int cmd_play(const struct shell *sh, size_t argc, char **argv)
{
	bool loop = argc == 3U;
	int ret;

	if (loop && strcmp(argv[2], "loop") != 0) {
		shell_error(sh, "usage: audio play <path> [loop]");
		return -EINVAL;
	}
	ret = audio_player_play(argv[1], loop);
	switch (ret) {
	case 0:
		shell_print(sh, "audio: play requested: %s%s", argv[1], loop ? " (loop)" : "");
		break;
	case -EBUSY:
		shell_error(sh, "audio is busy; run 'audio stop' first");
		break;
	case -ENAMETOOLONG:
		shell_error(sh, "path too long (max %u)", AUDIO_PATH_MAX - 1U);
		return -EINVAL;
	default:
		shell_error(sh, "path must start with /SD:/ or /USB:/");
	}
	return ret;
}

static int cmd_stop(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	switch (audio_player_stop()) {
	case -EALREADY:
		shell_print(sh, "audio: idle");
		break;
	case -EAGAIN:
		shell_print(sh, "audio: stop requested");
		break;
	default:
		shell_print(sh, "audio: stopped");
	}
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct audio_status status;
	struct suniv_codec_stats stats;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	audio_player_status(&status);
	shell_print(sh, "state=%s last_result=%d", status.busy ? "busy" : "idle",
		    status.last_result);
	if (status.input.sample_rate) {
		shell_print(sh, "file: %s (%u Hz %s %s)", status.path, status.input.sample_rate,
			    status.input.channels == 1U ? "mono" : "stereo", status.format);
		shell_print(sh, "pcm: %s/%u -> %u-bit %s", pcm_format_name(status.input.format),
			    status.input.valid_bits, PLAYBACK_BITS, status.direct ? "direct" : "converted");
		if (status.duration_ms) {
			shell_print(sh, "duration: %u ms", status.duration_ms);
		}
	}
	shell_print(sh, "app: blocks=%u underruns=%u drops=%u loops=%u "
		    "read_errors=%u bytes=%llu",
		    status.output.blocks, status.output.underruns, status.output.drops,
		    status.loops, status.read_errors, (unsigned long long)status.bytes);
	if (pcm_output_get_codec_stats(&stats) == 0) {
		shell_print(sh, "driver: tx=%u tx_underrun=%u tx_overrun=%u "
			    "tx_err=%u rx=%u rx_overrun=%u rx_err=%u",
			    stats.tx_blocks, stats.tx_underruns, stats.tx_overruns,
			    stats.tx_errors, stats.rx_blocks, stats.rx_overruns, stats.rx_errors);
	} else {
		shell_print(sh, "driver: stats unavailable");
	}
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(
	audio_cmds,
	SHELL_CMD_ARG(play, NULL, "Play audio: play <path> [loop]", cmd_play, 2, 1),
	SHELL_CMD_ARG(stop, NULL, "Stop current playback", cmd_stop, 1, 0),
	SHELL_CMD_ARG(status, NULL, "Show playback and codec DMA counters", cmd_status, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(audio, &audio_cmds,
		   AUDIO_FORMATS "audio player over /SD: or /USB:", NULL);
