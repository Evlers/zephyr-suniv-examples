/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Video engine diagnostic shell commands.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/video/suniv_ve.h>
#include <zephyr/shell/shell.h>

#include "ve_usb.h"
#include "video_common.h"

static int cmd_ve_usb(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return ve_usb_status(sh);
}

static int cmd_ve_info(const struct shell *sh, size_t argc, char **argv)
{
	struct suniv_ve_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = suniv_ve_get_info(video_ve_dev(), &info);
	if (ret != 0) {
		shell_error(sh, "VE info failed: %d", ret);
		return ret;
	}
	shell_print(sh, "version=0x%04x pll=%u Hz sram_map=0x%08x irq_count=%u",
		    info.version, info.pll_rate, info.sram_map,
		    info.irq_count);
	return 0;
}

static int cmd_ve_reset(const struct shell *sh, size_t argc, char **argv)
{
	struct suniv_ve_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!video_output_claim()) {
		shell_error(sh, "Stop playback before resetting VE");
		return -EBUSY;
	}
	ret = suniv_ve_reset(video_ve_dev());
	video_output_release();
	if (ret != 0) {
		shell_error(sh, "VE reset failed: %d", ret);
		return ret;
	}
	ret = suniv_ve_get_info(video_ve_dev(), &info);
	if (ret != 0) {
		shell_error(sh, "VE info after reset failed: %d", ret);
		return ret;
	}
	shell_print(sh, "VE reset; version=0x%04x", info.version);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(ve_cmds,
	SHELL_CMD(info, NULL, "Show VE version, PLL and IRQ counters",
		  cmd_ve_info),
	SHELL_CMD(reset, NULL, "Toggle the VE reset line", cmd_ve_reset),
	SHELL_CMD(usb, NULL, "Show USB host and mass storage status",
		  cmd_ve_usb),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(ve, &ve_cmds, "Video engine diagnostics", NULL);
