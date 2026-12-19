/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MP4 shell commands.
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/shell/shell.h>

#include "mp4_player.h"

static int parse_time(const char *arg)
{
	char *end;
	errno = 0;
	long value = strtol(arg, &end, 10);
	return errno || arg == end || *end || value < 0 || value > INT32_MAX ? -EINVAL : (int)value;
}

static int command(size_t argc, char **argv)
{
	const char *cmd = argv[1];
	if ((!strcmp(cmd, "play") || !strcmp(cmd, "bench") || !strcmp(cmd, "wb") ||
	     !strcmp(cmd, "check")) &&
	    (argc == 3 || argc == 4)) {
		enum mp4_mode mode = !strcmp(cmd, "check")   ? MP4_CHECK
				     : !strcmp(cmd, "wb")    ? MP4_WB
				     : !strcmp(cmd, "bench") ? MP4_BENCH
							     : MP4_PLAY;
		return mp4_player_start(argv[2], mode, argc == 4 ? parse_time(argv[3]) : 0);
	}
	if (argc == 3 && !strcmp(cmd, "seek")) {
		return mp4_player_request(MP4_SEEK, parse_time(argv[2]));
	}
	if (argc == 2) {
		if (!strcmp(cmd, "stop")) {
			return mp4_player_request(MP4_STOP, 0);
		}
		if (!strcmp(cmd, "pause")) {
			return mp4_player_request(MP4_PAUSE, 0);
		}
		if (!strcmp(cmd, "resume")) {
			return mp4_player_request(MP4_RESUME, 0);
		}
	}
	return -EINVAL;
}

static uint32_t average(const struct mp4_cost *cost)
{
	return cost->count ? cost->total_us / cost->count : 0;
}

static void timings(const struct shell *sh, const struct playback_stats *st)
{
	uint32_t fps = st->interval.total_us
			       ? (uint64_t)st->interval.count * 100000000U / st->interval.total_us
			       : 0;
	shell_print(sh, "mode=%s fps=%u.%02u interval_us=%u max_interval_us=%u",
		    st->mode == MP4_PLAY    ? "play"
		    : st->mode == MP4_WB    ? "wb"
		    : st->mode == MP4_BENCH ? "bench"
					    : "check",
		    fps / 100U, fps % 100U, average(&st->interval), st->interval.max_us);
	if (st->mode != MP4_CHECK) {
		shell_print(sh, "buffers=%u vsync_gaps(1/2/3+)=%u/%u/%u path=%s",
			    MP4_OUTPUT_BUFFERS, st->refresh_gaps[0],
			    st->refresh_gaps[1], st->refresh_gaps[2], st->writeback ? "wb" : "direct");
	}
	shell_print(sh,
		    "us(avg/max) index=%u/%u read=%u/%u stall=%u/%u decode=%u/%u wb=%u/%u "
		    "pace=%u/%u %s=%u/%u",
		    average(&st->index), st->index.max_us, average(&st->read), st->read.max_us,
		    average(&st->stall), st->stall.max_us, average(&st->decode), st->decode.max_us,
		    average(&st->wb), st->wb.max_us, average(&st->pace), st->pace.max_us,
		    st->mode == MP4_CHECK ? "crc" : "present", average(&st->output),
		    st->output.max_us);
}

static int cmd_mp4(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "status")) {
		struct playback_stats st = mp4_player_status();
		const char *state = st.running ? (st.paused ? "paused" : "running")
					       : (st.result == -ECANCELED ? "stopped" : "done");
		shell_print(sh,
			    "%s ret=%d tracks=%u samples=%u from=%u frames=%u wb_crc=%08x "
			    "open_pages=%u pages=%u open_ms=%u seek_ms=%u elapsed_ms=%u "
			    "discarded=%u",
			    state, st.result, st.tracks, st.samples, st.first, st.frames, st.crc,
			    st.open_pages, st.pages, st.open_ms, st.seek_ms, st.elapsed_ms,
			    st.discarded);
		if (st.frames) {
			timings(sh, &st);
		}
		return 0;
	}
	int rc = command(argc, argv);
	if (rc) {
		shell_error(sh, "MP4 command failed (%d)", rc);
	} else if (argc >= 3 && strcmp(argv[1], "seek")) {
		shell_print(sh, "MP4 %s queued: %s (ve_mp4 status)", argv[1], argv[2]);
	}
	return rc;
}

SHELL_CMD_ARG_REGISTER(
	ve_mp4, NULL,
	"play|bench|wb|check <path> [ms] | status | pause | resume | seek <ms> | stop", cmd_mp4, 2,
	2);
