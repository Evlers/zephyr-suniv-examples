/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * LVGL demo + DEBE LAYER1 overlay integration test.
 *
 * LVGL renders into the primary (LAYER0) ARGB8888 framebuffer.  This module
 * adds a translucent black status bar on LAYER1 through the suniv plane API,
 * proving that the UI and an independent hardware plane coexist.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define PANEL_WIDTH  DT_PROP(DISPLAY_NODE, width)
#define PANEL_HEIGHT DT_PROP(DISPLAY_NODE, height)

#define BAR_HEIGHT 100U
#define TOP_BAR_HEIGHT 60U

static const struct device *const display = DEVICE_DT_GET(DISPLAY_NODE);
static uint8_t bar[PANEL_WIDTH * BAR_HEIGHT * 4U] __aligned(32);
static uint8_t top_bar[PANEL_WIDTH * TOP_BAR_HEIGHT * 4U] __aligned(32);

static void fill_bar(void)
{
	for (size_t y = 0U; y < BAR_HEIGHT; y++) {
		for (size_t x = 0U; x < PANEL_WIDTH; x++) {
			size_t index = (y * PANEL_WIDTH + x) * 4U;
			bool border = y < 2U;
			uint8_t value = border ? 0xffU : 0x00U;
			uint8_t alpha = border ? 0xffU : 0xa0U;

			/* B, G, R, A: translucent black with an opaque top edge. */
			bar[index + 0U] = value;
			bar[index + 1U] = value;
			bar[index + 2U] = value;
			bar[index + 3U] = alpha;
		}
	}
}

static void fill_top_bar(void)
{
	for (size_t y = 0U; y < TOP_BAR_HEIGHT; y++) {
		for (size_t x = 0U; x < PANEL_WIDTH; x++) {
			size_t index = (y * PANEL_WIDTH + x) * 4U;
			bool border = y >= TOP_BAR_HEIGHT - 2U;
			uint8_t value = border ? 0xffU : 0x00U;
			uint8_t alpha = border ? 0xffU : 0xc0U;

			/* B, G, R, A: translucent black with an opaque bottom edge. */
			top_bar[index + 0U] = value;
			top_bar[index + 1U] = value;
			top_bar[index + 2U] = value;
			top_bar[index + 3U] = alpha;
		}
	}
}

static int overlay_plane(const struct shell *sh, uint8_t plane,
			 const void *framebuffer, uint16_t y, uint16_t height,
			 uint8_t priority, bool enable)
{
	struct suniv_display_plane_cfg cfg = {
		.framebuffer = framebuffer,
		.x = 0U,
		.y = y,
		.width = PANEL_WIDTH,
		.height = height,
		.stride_px = PANEL_WIDTH,
		.format = PIXEL_FORMAT_ARGB_8888,
		.global_alpha = 255U,
		.alpha_enable = false,
		.priority = priority,
		.enable = enable,
	};
	int ret = suniv_display_plane_configure(display, plane, &cfg);

	if (ret != 0) {
		shell_error(sh, "plane %u configure failed: %d", plane, ret);
		return ret;
	}

	shell_print(sh, "LAYER%u overlay %s: %ux%u at y=%u", plane,
		    enable ? "on" : "off", PANEL_WIDTH, height, y);
	return 0;
}

static int cmd_lvgl_plane(const struct shell *sh, size_t argc, char **argv)
{
	bool enable;
	int ret;

	if (argc != 2U ||
	    (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
		shell_error(sh, "usage: lvgl_plane <on|off>");
		return -EINVAL;
	}

	enable = strcmp(argv[1], "on") == 0;
	if (enable) {
		fill_bar();
		fill_top_bar();
	}

	ret = overlay_plane(sh, 1U, bar,
			    (uint16_t)(PANEL_HEIGHT - BAR_HEIGHT), BAR_HEIGHT,
			    1U, enable);
	if (ret != 0) {
		return ret;
	}

	return overlay_plane(sh, 2U, top_bar, 0U, TOP_BAR_HEIGHT, 2U, enable);
}

SHELL_CMD_ARG_REGISTER(lvgl_plane, NULL,
		       "LVGL demo + LAYER1/2 overlay bars: lvgl_plane <on|off>",
		       cmd_lvgl_plane, 2, 0);
