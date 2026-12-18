/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single-frame JPEG decode and display commands.
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/drivers/video/suniv_ve.h>
#include <zephyr/shell/shell.h>

#include "jpeg_images.h"
#include "jpeg_wb.h"
#include "mjpeg_player.h"
#include "video_common.h"

static int cmd_list(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (size_t i = 0U; i < jpeg_test_image_count; i++) {
		shell_print(sh, "%u: %s (%u bytes)", (unsigned int)i,
			    jpeg_test_images[i].name,
			    (unsigned int)jpeg_test_images[i].size);
	}
	return 0;
}

static int cmd_decode(const struct shell *sh, size_t argc, char **argv)
{
	const struct device *ve_dev = video_ve_dev();
	const struct device *display = video_display_dev();
	unsigned long index;
	unsigned long layer = 0U;
	const struct jpeg_test_image *img;
	struct suniv_ve_jpeg_result res;
	uint8_t *jpeg_out;
	size_t capacity;
	struct suniv_display_frame frame = {0};
	struct suniv_display_stats stats;
	uint16_t dst_x, dst_y, dst_w, dst_h;
	char *end = NULL;
	int ret;

	if (argc < 2U) {
		shell_error(sh, "usage: ve_jpeg decode <index> [layer N]");
		return -EINVAL;
	}
	index = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0') {
		shell_error(sh, "invalid image index: %s", argv[1]);
		return -EINVAL;
	}
	if (argc == 4U && strcmp(argv[2], "layer") == 0) {
		layer = strtoul(argv[3], &end, 0);
		if (end == argv[3] || *end != '\0' || layer > 3UL) {
			shell_error(sh, "invalid layer: %s", argv[3]);
			return -EINVAL;
		}
	} else if (argc != 2U) {
		shell_error(sh, "usage: ve_jpeg decode <index> [layer N]");
		return -EINVAL;
	}
	if (index >= jpeg_test_image_count) {
		shell_error(sh, "image index out of range (0..%u)",
			    (unsigned int)(jpeg_test_image_count - 1U));
		return -EINVAL;
	}
	if (!device_is_ready(ve_dev)) {
		shell_error(sh, "VE is not ready");
		return -ENODEV;
	}
	if (!device_is_ready(display)) {
		shell_error(sh, "display is not ready");
		return -ENODEV;
	}

	jpeg_out = mjpeg_player_acquire_output(&capacity);
	if (jpeg_out == NULL) {
		shell_error(sh, "MJPEG playback is active; run 've_mjpeg stop' first");
		return -EBUSY;
	}
	img = &jpeg_test_images[index];
	/* This diagnostic hashes whole MB32 planes, including padding the
	 * VE need not write. Keep checksums independent of the last user of
	 * this back buffer. Playback does not need this initialization. */
	memset(jpeg_out, 0, capacity);
	ret = suniv_ve_jpeg_decode(ve_dev, img->data, img->size,
				   jpeg_out, capacity, &res);
	if (ret != 0) {
		shell_error(sh, "decode failed: %d", ret);
		goto out;
	}
	shell_print(sh, "decoded %s: %ux%u %s -> %s stride=%u luma=%u chroma=%u time=%u us",
		    img->name, res.width, res.height,
		    video_subsampling_name(res.subsampling),
		    video_output_name(res.output),
		    res.stride, res.luma_size, res.chroma_size, res.decode_us);
	shell_print(sh, "crc y=%08x uv=%08x",
		    video_crc32(jpeg_out, res.luma_size),
		    video_crc32(jpeg_out + res.luma_size, res.chroma_size));

	if (suniv_display_get_stats(display, &stats) != 0 || stats.blanked) {
		ret = display_blanking_off(display);
		if (ret != 0) {
			shell_error(sh, "blanking off failed: %d", ret);
			goto out;
		}
	}

	frame.color_range = SUNIV_DISPLAY_RANGE_FULL;
	frame.fmt = (res.output == SUNIV_VE_JPEG_OUT_NV16_TILED) ?
		SUNIV_DISPLAY_FMT_NV16_TILED : SUNIV_DISPLAY_FMT_NV12_TILED;
	frame.data[0] = jpeg_out;
	frame.data[1] = jpeg_out + res.luma_size;
	frame.stride[0] = res.stride;
	frame.stride[1] = res.stride;
	frame.width = res.width;
	frame.height = res.height;

	video_fit_rect(res.width, res.height, &dst_x, &dst_y, &dst_w, &dst_h);
	ret = suniv_display_present_scaled(display, (uint8_t)layer, &frame,
					   dst_x, dst_y, dst_w, dst_h);
	if (ret != 0) {
		shell_error(sh, "display present failed: %d", ret);
		goto out;
	}
	shell_print(sh, "presented on layer %lu: %ux%u at %u,%u",
		    layer, dst_w, dst_h, dst_x, dst_y);

out:
	mjpeg_player_release_output(ret == 0);
	return ret;
}

SHELL_STATIC_SUBCMD_SET_CREATE(ve_jpeg_cmds,
	SHELL_CMD(list, NULL, "List embedded JPEG test images", cmd_list),
	SHELL_CMD_ARG(decode, NULL,
		      "Decode and display an image: decode <index> [layer N]",
		      cmd_decode, 2, 2),
	SHELL_CMD_ARG(wb, NULL,
		      "Decode and write back via DEFE: wb <index> [dst_w dst_h]",
		      jpeg_cmd_wb, 2, 2),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(ve_jpeg, &ve_jpeg_cmds, "VE JPEG hardware decode tests",
		   NULL);
