/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shell controls for MP4 playback.
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/shell/shell.h>
#include "player.h"

#if defined(CONFIG_VIDEO_SHELL)
#error "Disable CONFIG_VIDEO_SHELL to reserve the video command for MP4 playback"
#endif

static int32_t position(const char *s)
{
	char *end;
	if (!s || *s < '0' || *s > '9') {
		return -1;
	}
	errno = 0;
	unsigned long value = strtoul(s, &end, 10);
	return errno || *end || value > INT32_MAX ? -1 : (int32_t)value;
}

static int cmd_play(const struct shell *sh, size_t argc, char **argv)
{
	int32_t ms = 0;
	int rc;

	if (argc == 3U) {
		ms = position(argv[2]);
		if (ms < 0) {
			shell_error(sh, "usage: video play <path> [ms]");
			return -EINVAL;
		}
	}

	rc = player_start(argv[1], ms);
	if (rc == -EINVAL) {
		shell_error(sh, "invalid path '%s': use /SD:/file.mp4, "
			    "/USB:/file.mp4 or /DDR:/file.mp4", argv[1]);
	} else if (rc == -EBUSY) {
		shell_error(sh, "playback active; run 'video stop' first");
	} else if (rc != 0) {
		shell_error(sh, "play failed (%d)", rc);
	}
	return rc;
}

static int cmd_pause(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return player_control(PLAYER_PAUSE, 0);
}

static int cmd_resume(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return player_control(PLAYER_RESUME, 0);
}

static int cmd_seek(const struct shell *sh, size_t argc, char **argv)
{
	int32_t ms = position(argv[1]);

	if (ms < 0) {
		shell_error(sh, "usage: video seek <ms>");
		return -EINVAL;
	}
	return player_control(PLAYER_SEEK, ms);
}

static int cmd_stop(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return player_control(PLAYER_STOP, 0);
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct progress s = player_status();
	const char *state = s.playing ? (s.paused ? "paused" : "playing") : "idle";

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "state=%s result=%d frames=%u samples=%u first=%u size=%ux%u path=%s",
		    state, s.result, s.frames, s.samples, s.first, s.width, s.height,
		    !s.frames     ? "pending"
		    : s.writeback ? "wb"
				  : "direct");
	shell_print(sh, "position_ms=%u duration_ms=%u elapsed_ms=%u pages=%u discarded=%u",
		    (uint32_t)s.position_ms, (uint32_t)s.duration_ms, s.elapsed_ms, s.pages,
		    s.discarded);
	shell_print(sh, "late_dropped=%u clipped=%u", s.late_dropped, s.clipped);
	if (s.frames) {
		uint32_t rate =
			s.interval_us ? (uint64_t)s.intervals * 100000000U / s.interval_us : 0;
		shell_print(sh,
			    "pipeline=%s surfaces=%u fps=%u.%02u max_interval_us=%u fence_us=%u",
			    s.parallel ? "on" : "off",
			    (unsigned int)CONFIG_VIDEO_SUNIV_M2M_SURFACES, rate / 100, rate % 100,
			    s.max_interval_us, (uint32_t)(s.display_wait_us / s.frames));
		shell_print(sh, "us/frame decode=%u present=%u reader_wait=%u",
			    (uint32_t)(s.decode_us / s.frames), (uint32_t)(s.display_us / s.frames),
			    (uint32_t)(s.stall_us / s.frames));
	}
	if (s.audio_rate || s.audio_error) {
		shell_print(sh,
			    "audio=%uHz %uch aac_frames=%u dma_blocks=%u underruns=%u decode_us=%u error=%d",
			    s.audio_rate, s.audio_channels, s.audio_frames, s.audio_blocks,
			    s.audio_underruns,
			    s.audio_frames ? (uint32_t)(s.audio_decode_us / s.audio_frames) : 0,
			    s.audio_error);
	}
	if (s.av_sync_frames) {
		shell_print(sh, "av_sync avg_us=%u max_us=%u frames=%u",
			    (uint32_t)(s.av_sync_abs_us / s.av_sync_frames), s.av_sync_max_us,
			    s.av_sync_frames);
		shell_print(sh, "audio_minus_video_us=%d video_ahead_us=%u video_behind_us=%u",
			    (int32_t)(s.av_sync_signed_us / s.av_sync_frames),
			    s.video_ahead_us, s.video_behind_us);
	}
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(
	video_cmds,
	SHELL_CMD_ARG(play, NULL, "Play MP4: play <path> [ms]", cmd_play, 2, 1),
	SHELL_CMD(pause, NULL, "Pause playback", cmd_pause),
	SHELL_CMD(resume, NULL, "Resume playback", cmd_resume),
	SHELL_CMD_ARG(seek, NULL, "Seek to position: seek <ms>", cmd_seek, 2, 0),
	SHELL_CMD(stop, NULL, "Stop playback", cmd_stop),
	SHELL_CMD(status, NULL, "Show playback state and statistics", cmd_status),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(video, &video_cmds, "MP4 AVC/AAC playback", NULL);
