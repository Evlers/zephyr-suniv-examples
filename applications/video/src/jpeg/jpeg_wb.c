/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * DEFE JPEG write-back test command.
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/drivers/video/suniv_ve.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#include "jpeg_images.h"
#include "jpeg_wb.h"
#include "mjpeg_player.h"
#include "suniv_wb_guard.h"
#include "video_common.h"

/* DEFE write-back test destination (ARGB8888) with guard bands.  Cover the
 * largest built-in still image as well as the panel for 1:1 write-back. */
#define WB_MAX_WIDTH MAX(VIDEO_PANEL_WIDTH, JPEG_TEST_MAX_WIDTH)
#define WB_MAX_HEIGHT MAX(VIDEO_PANEL_HEIGHT, JPEG_TEST_MAX_HEIGHT)
#define WB_IMAGE_MAX ROUND_UP(WB_MAX_WIDTH * WB_MAX_HEIGHT * 4U, 32U)
#define WB_LEN_MAX (WB_IMAGE_MAX + WB_PAD_BYTES)
static uint8_t wb_guard[WB_GUARD_BYTES + WB_LEN_MAX + WB_GUARD_BYTES]
	__aligned(32);

int jpeg_cmd_wb(const struct shell *sh, size_t argc, char **argv)
{
	const struct device *ve_dev = video_ve_dev();
	const struct device *display = video_display_dev();
	unsigned long index;
	unsigned long dst_w = 0UL, dst_h = 0UL;
	const struct jpeg_test_image *img;
	struct suniv_ve_jpeg_result res;
	uint8_t *jpeg_out;
	size_t capacity;
	struct suniv_display_frame frame = {0};
	struct suniv_display_stats stats;
	uint8_t *dst = wb_guard + WB_GUARD_BYTES;
	size_t bytes;
	size_t wb_len;
	size_t samples[8][2];
	uint32_t t0, elapsed_us;
	int guard_ret;
	bool color_ok = true;
	char *end = NULL;
	int ret;

	if (argc != 2U && argc != 4U) {
		shell_error(sh, "usage: ve_jpeg wb <index> [dst_w dst_h]");
		return -EINVAL;
	}
	index = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0') {
		shell_error(sh, "invalid image index: %s", argv[1]);
		return -EINVAL;
	}
	if (argc == 4U) {
		dst_w = strtoul(argv[2], &end, 0);
		if (end == argv[2] || *end != '\0') {
			shell_error(sh, "invalid dst width: %s", argv[2]);
			return -EINVAL;
		}
		dst_h = strtoul(argv[3], &end, 0);
		if (end == argv[3] || *end != '\0') {
			shell_error(sh, "invalid dst height: %s", argv[3]);
			return -EINVAL;
		}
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
	ret = suniv_ve_jpeg_decode(ve_dev, img->data, img->size,
				   jpeg_out, capacity, &res);
	if (ret != 0) {
		shell_error(sh, "decode failed: %d", ret);
		goto out;
	}
	if (dst_w == 0UL) {
		dst_w = res.width;
	}
	if (dst_h == 0UL) {
		dst_h = res.height;
	}
	if (dst_w == 0UL || dst_h == 0UL || dst_w > 1280UL || dst_h > 1280UL ||
	    (size_t)dst_w > SIZE_MAX / 4U / dst_h) {
		shell_error(sh, "invalid destination size");
		ret = -EINVAL;
		goto out;
	}
	bytes = (size_t)dst_w * dst_h * 4U;
	if (bytes > WB_IMAGE_MAX) {
		shell_error(sh, "destination %lux%lu too large (max %u bytes)",
			    dst_w, dst_h, (unsigned int)WB_IMAGE_MAX);
		ret = -EINVAL;
		goto out;
	}
	wb_len = ROUND_UP(bytes, 32U) + WB_PAD_BYTES;

	shell_print(sh, "decoded %s: %ux%u %s -> %s stride=%u time=%u us",
		    img->name, res.width, res.height,
		    video_subsampling_name(res.subsampling),
		    video_output_name(res.output),
		    res.stride, res.decode_us);

	frame.color_range = SUNIV_DISPLAY_RANGE_FULL;
	frame.fmt = (res.output == SUNIV_VE_JPEG_OUT_NV16_TILED) ?
		SUNIV_DISPLAY_FMT_NV16_TILED : SUNIV_DISPLAY_FMT_NV12_TILED;
	frame.data[0] = jpeg_out;
	frame.data[1] = jpeg_out + res.luma_size;
	frame.stride[0] = res.stride;
	frame.stride[1] = res.stride;
	frame.width = res.width;
	frame.height = res.height;

	/* Only write-back needs exclusive use of the frontend. */
	ret = suniv_display_scaled_stop(display);
	if (ret != 0) {
		shell_error(sh, "display stop failed: %d", ret);
		goto out;
	}
	ret = wb_guard_prepare(wb_guard, wb_len);
	if (ret != 0) {
		shell_error(sh, "guard flush failed: %d", ret);
		goto out;
	}
	t0 = k_cycle_get_32();
	ret = suniv_display_writeback_scaled(display, &frame,
					     (uint16_t)dst_w, (uint16_t)dst_h,
					     dst, wb_len);
	elapsed_us = k_cyc_to_us_floor32(k_cycle_get_32() - t0);
	guard_ret = wb_guard_check(wb_guard, wb_len);
	if (guard_ret != 0) {
		shell_error(sh, "guard=%s error=%d",
			    guard_ret == -EOVERFLOW ? "CORRUPT" : "CACHE_ERROR", guard_ret);
		ret = guard_ret;
		goto out;
	}
	if (ret != 0) {
		shell_error(sh, "write-back failed: %d", ret);
		goto out;
	}
	shell_print(sh, "write-back %s %ux%u -> %lux%lu (%zu bytes) "
		    "time=%u us guard=ok crc=%08x",
		    video_output_name(res.output), res.width, res.height,
		    dst_w, dst_h, bytes, elapsed_us,
		    video_crc32(dst, bytes));

	/* Sample the interior of each of the eight colour bars; allow for
	 * JPEG loss and the BT.601 CSC rounding. */
	for (size_t bar = 0U; bar < 8U; bar++) {
		size_t sx = (size_t)((2U * bar + 1U) * res.width) / 16U;
		size_t sy = res.height / 3U;

		if (sx % 32U >= 28U && sx >= 4U) {
			sx -= 4U;
		} else if (sx % 32U < 4U && sx + 4U < res.width) {
			sx += 4U;
		}
		if (sy % 32U >= 28U && sy >= 4U) {
			sy -= 4U;
		} else if (sy % 32U < 4U && sy + 4U < res.height) {
			sy += 4U;
		}
		samples[bar][0] = (sx * dst_w) / res.width;
		samples[bar][1] = (sy * dst_h) / res.height;
	}
	static const uint8_t bars[8][3] = {
		{ 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 },
		{ 0, 255, 0 }, { 255, 0, 255 }, { 255, 0, 0 },
		{ 0, 0, 255 }, { 0, 0, 0 },
	};
	for (size_t bar = 0U; bar < 8U; bar++) {
		size_t dx = samples[bar][0];
		size_t dy = samples[bar][1];
		size_t off = dy * (size_t)dst_w + dx;
		uint32_t word;

		memcpy(&word, &dst[off * 4U], sizeof(word));
		int dr = (int)((word >> 16) & 0xffU) - (int)bars[bar][0];
		int dg = (int)((word >> 8) & 0xffU) - (int)bars[bar][1];
		int db = (int)(word & 0xffU) - (int)bars[bar][2];
		int da = (int)((word >> 24) & 0xffU) - 0xff;

		if (dr < -64 || dr > 64 || dg < -64 || dg > 64 ||
		    db < -64 || db > 64 || da < -8 || da > 8) {
			color_ok = false;
		}
		shell_print(sh, "  bar%u dst(%zu,%zu) got=0x%08x",
			    (unsigned int)bar, dx, dy, word);
	}
	shell_print(sh, "colors=%s", color_ok ? "ok" : "MISMATCH");
	if (suniv_display_get_stats(display, &stats) == 0) {
		shell_print(sh, "writebacks=%u wb_errors=%u fe_errors=%u",
			    stats.fe_writebacks, stats.fe_writeback_errors,
			    stats.fe_errors);
	}
	ret = color_ok ? 0 : -EILSEQ;

out:
	mjpeg_player_release_output(false);
	return ret;
}
