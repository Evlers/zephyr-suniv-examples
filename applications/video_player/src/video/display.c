/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Direct and write-back presentation of tiled video surfaces.
 */

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/sys/util.h>
#include "display.h"

#define PANEL   DT_CHOSEN(zephyr_display)
#define PANEL_W DT_PROP(PANEL, width)
#define PANEL_H DT_PROP(PANEL, height)
#define LAYER   1U
static const struct device *const lcd = DEVICE_DT_GET(PANEL);
static uint16_t src_w, src_h, x, y, w, h;
static bool opened;
#ifdef CONFIG_VIDEO_PLAYER_WRITEBACK
#define RGB_BYTES ROUND_UP(PANEL_W * PANEL_H * 4U + 32U, 32U)
static uint8_t rgb[2][RGB_BYTES] __aligned(32) __noinit;
static unsigned int next;
static bool writeback;
#endif

int screen_close(void)
{
	if (!opened) {
		return 0;
	}
	int rc = suniv_display_scaled_stop(lcd);
	if (!rc) {
		rc = suniv_display_plane_configure(lcd, LAYER,
						   &(struct suniv_display_plane_cfg){0});
	}
	if (!rc) {
		opened = false;
	}
	return rc;
}

int screen_open(uint32_t width, uint32_t height, bool *wb)
{
	if (!device_is_ready(lcd)) {
		return -ENODEV;
	}
	if (opened || !width || !height) {
		return -EINVAL;
	}
	int rc = display_blanking_off(lcd);
	if (rc) {
		return rc;
	}
	src_w = width;
	src_h = height;
	if (PANEL_W * height <= PANEL_H * width) {
		w = PANEL_W;
		h = MAX(1U, height * PANEL_W / width);
	} else {
		w = MAX(1U, width * PANEL_H / height);
		h = PANEL_H;
	}
	x = (PANEL_W - w) / 2U;
	y = (PANEL_H - h) / 2U;
#ifdef CONFIG_VIDEO_PLAYER_WRITEBACK
	next = 0;
	/* Nano's 720p to 480x270 workload crosses the direct scanout
	 * bandwidth limit before the synchronous write-back crossover.
	 */
	uint32_t ratio = IS_ENABLED(CONFIG_VIDEO_PLAYER_PIPELINE) ? 7U : 8U;
	writeback = width * height >= ratio * w * h;
	*wb = writeback;
#else
	*wb = false;
#endif
	opened = true;
	return 0;
}

static struct suniv_display_frame source_frame(const struct picture *pic)
{
	return (struct suniv_display_frame){
		.fmt = SUNIV_DISPLAY_FMT_NV12_TILED,
		.data = {pic->y, pic->uv},
		.stride = {pic->pitch, pic->pitch},
		.width = src_w,
		.height = src_h,
		.color_range =
			pic->full_range ? SUNIV_DISPLAY_RANGE_FULL : SUNIV_DISPLAY_RANGE_LIMITED,
	};
}

int screen_prepare(struct picture *pic)
{
#ifdef CONFIG_VIDEO_PLAYER_WRITEBACK
	if (writeback && !pic->writeback_ready) {
		struct suniv_display_frame frame = source_frame(pic);
		int rc = suniv_display_writeback_scaled(lcd, &frame, w, h, rgb[next],
							sizeof(rgb[next]));

		if (rc) {
			return rc;
		}
		pic->writeback_ready = true;
	}
#else
	ARG_UNUSED(pic);
#endif
	return 0;
}

int screen_show(struct picture *pic)
{
#ifdef CONFIG_VIDEO_PLAYER_WRITEBACK
	if (writeback) {
		struct suniv_display_plane_cfg cfg = {
			.enable = true,
			.format = PIXEL_FORMAT_XRGB_8888,
			.framebuffer = rgb[next],
			.width = w,
			.height = h,
			.x = x,
			.y = y,
			.priority = 1,
			.global_alpha = 255,
		};
		int rc = screen_prepare(pic);

		if (!rc) {
			rc = suniv_display_plane_configure(lcd, LAYER, &cfg);
		}
		if (!rc) {
			next ^= 1U;
		}
		return rc;
	}
#endif
	struct suniv_display_frame frame = source_frame(pic);

	return suniv_display_present_scaled(lcd, LAYER, &frame, x, y, w, h);
}

uint32_t screen_edge(uint32_t *period)
{
	struct suniv_display_stats stats = {0};
	suniv_display_get_stats(lcd, &stats);
	*period = stats.vsync_period_cycles;
	return stats.last_vsync_cycle;
}
