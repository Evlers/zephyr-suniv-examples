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
#include "ve_usb.h"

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

static int command(const struct shell *sh, size_t argc, char **argv)
{
	if (argc < 2) {
		return -EINVAL;
	}
	const char *op = argv[1];
	if (!strcmp(op, "play") && (argc == 3 || argc == 4)) {
		return player_start(argv[2], argc == 4 ? position(argv[3]) : 0);
	}
	if (!strcmp(op, "seek") && argc == 3) {
		return player_control(PLAYER_SEEK, position(argv[2]));
	}
	if (argc != 2) {
		return -EINVAL;
	}
	if (!strcmp(op, "pause")) {
		return player_control(PLAYER_PAUSE, 0);
	}
	if (!strcmp(op, "resume")) {
		return player_control(PLAYER_RESUME, 0);
	}
	if (!strcmp(op, "stop")) {
		return player_control(PLAYER_STOP, 0);
	}
	if (!strcmp(op, "usb")) {
		return ve_usb_status(sh);
	}
	if (strcmp(op, "status")) {
		return -EINVAL;
	}
	struct progress s = player_status();
	const char *state = s.playing ? (s.paused ? "paused" : "playing") : "idle";
	shell_print(sh, "state=%s result=%d frames=%u samples=%u first=%u size=%ux%u path=%s",
		    state, s.result, s.frames, s.samples, s.first, s.width, s.height,
		    !s.frames     ? "pending"
		    : s.writeback ? "wb"
				  : "direct");
	shell_print(sh, "position_ms=%u duration_ms=%u elapsed_ms=%u pages=%u discarded=%u",
		    (uint32_t)s.position_ms, (uint32_t)s.duration_ms, s.elapsed_ms, s.pages,
		    s.discarded);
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
	return 0;
}
SHELL_CMD_REGISTER(player, NULL,
		   "play <path> [ms] | pause | resume | seek <ms> | stop | status | usb", command);

int main(void)
{
	ve_usb_init();
	printk("MP4/AVC player ready. Run player play /SD:/clip.mp4\n");
	return 0;
}
