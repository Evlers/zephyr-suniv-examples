/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shell commands for the suniv CSI example.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/shell/shell.h>

#include "csi_app.h"

static int cmd_csi_capture(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t pixelformat = VIDEO_PIX_FMT_RGB565;
	uint32_t width = CSI_DEFAULT_WIDTH;
	uint32_t height = CSI_DEFAULT_HEIGHT;
	int ret;

	if (argc > 1) {
		if (strcmp(argv[1], "rgb565") == 0) {
			pixelformat = VIDEO_PIX_FMT_RGB565;
		} else if (strcmp(argv[1], "yuyv") == 0) {
			pixelformat = VIDEO_PIX_FMT_YUYV;
		} else {
			shell_error(sh, "pixel format must be rgb565 or yuyv");
			return -EINVAL;
		}
	}

	if (argc > 2) {
		int err = 0;

		width = shell_strtoul(argv[2], 10, &err);
		if (err != 0 || width == 0U || width > UINT16_MAX) {
			shell_error(sh, "invalid width");
			return -EINVAL;
		}
	}

	if (argc > 3) {
		int err = 0;

		height = shell_strtoul(argv[3], 10, &err);
		if (err != 0 || height == 0U || height > UINT16_MAX) {
			shell_error(sh, "invalid height");
			return -EINVAL;
		}
	}

	ret = capture_frame(pixelformat, width, height);
	if (ret == -EBUSY && preview_running()) {
		shell_error(sh, "preview is running (%d), run csi_preview off first", ret);
	} else if (ret < 0) {
		shell_error(sh, "capture failed (%d)", ret);
	}

	return ret;
}

static int preview_command(const struct shell *sh, size_t argc, char **argv)
{
	if (argc != 2U) {
		shell_error(sh, "usage: csi_preview on|fit|off");
		return -EINVAL;
	}

	if (strcmp(argv[1], "on") == 0) {
		return preview_start(sh, false);
	}
	if (strcmp(argv[1], "fit") == 0) {
		return preview_start(sh, true);
	}
	if (strcmp(argv[1], "off") == 0) {
		return preview_stop(sh);
	}

	shell_error(sh, "usage: csi_preview on|fit|off");
	return -EINVAL;
}

static int cmd_csi_preview(const struct shell *sh, size_t argc, char **argv)
{
	if (k_mutex_lock(&csi_control, K_NO_WAIT)) {
		return -EBUSY;
	}
	int ret = preview_command(sh, argc, argv);

	k_mutex_unlock(&csi_control);
	return ret;
}

static int cmd_csi_stats(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	preview_print_stats(sh);
	return 0;
}

static int cmd_csi_test_pattern(const struct shell *sh, size_t argc, char **argv)
{
	const struct device *csi = csi_video_dev();
	struct video_control ctrl = {
		.id = VIDEO_CID_TEST_PATTERN,
	};
	unsigned long value;
	int err = 0;
	int ret;

	if (!csi_available()) {
		shell_error(sh, "CSI is not enabled; build with a camera board overlay");
		return -ENODEV;
	}

	if (argc != 2U) {
		shell_error(sh, "usage: csi_test_pattern <0..4>");
		return -EINVAL;
	}

	value = shell_strtoul(argv[1], 10, &err);
	if (err != 0 || value > 4UL) {
		shell_error(sh, "pattern must be 0..4");
		return -EINVAL;
	}
	ctrl.val = (int32_t)value;

	if (k_mutex_lock(&csi_control, K_NO_WAIT)) {
		return -EBUSY;
	}
	ret = video_set_ctrl(csi, &ctrl);
	k_mutex_unlock(&csi_control);
	if (ret < 0) {
		shell_error(sh, "sensor rejected test pattern %d (%d)", ctrl.val, ret);
		return ret;
	}

	shell_print(sh, "sensor test pattern %d (0=off 1=bars 2=bars+roll "
		    "3=squares 4=squares+roll)", ctrl.val);
	return 0;
}

SHELL_CMD_ARG_REGISTER(csi_capture, NULL,
		       "Capture one frame: csi_capture [rgb565|yuyv] [width] [height]",
		       cmd_csi_capture, 1, 3);
SHELL_CMD_ARG_REGISTER(csi_test_pattern, NULL,
		       "Set the OV5640 test pattern: csi_test_pattern <0..4>",
		       cmd_csi_test_pattern, 2, 0);
SHELL_CMD_ARG_REGISTER(csi_preview, NULL,
		       "RGB preview on the panel: csi_preview on|fit|off",
		       cmd_csi_preview, 2, 0);
SHELL_CMD_REGISTER(csi_stats, NULL, "Show CSI/preview frame statistics",
		   cmd_csi_stats);
