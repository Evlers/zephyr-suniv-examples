/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel RGB display acceptance entry.  Exercises the standard Display API,
 * DEBE scanout, TCON VSYNC swap and the optional DDMA copy path.
 */

#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "app_watchdog.h"
#include "suniv_wb_guard.h"

/* Generated framebuffers must match the active panel, which is selected in
 * the board devicetree (480x800 on Evlers Reel, 480x272 on MangoPi R3 and
 * Lichee Nano). */
#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define PANEL_WIDTH  ((size_t)DT_PROP(DISPLAY_NODE, width))
#define PANEL_HEIGHT ((size_t)DT_PROP(DISPLAY_NODE, height))
#define BYTES_PER_PIXEL (2U + DT_ENUM_IDX_OR(DISPLAY_NODE, framebuffer_format, 0))
#define PANEL_BYTES  (PANEL_WIDTH * PANEL_HEIGHT * BYTES_PER_PIXEL)

/* Boards with a software-controlled backlight keep the panel dark until the
 * user asks for a frame; with a hardwired backlight the panel is already lit,
 * so show colour bars as soon as the display is ready. */
#define HAS_BACKLIGHT DT_NODE_HAS_PROP(DISPLAY_NODE, backlight)

static const struct device *const display = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
static uint8_t pattern[PANEL_BYTES] __aligned(32);
static uint8_t stress_pattern[PANEL_BYTES] __aligned(32);
static uint8_t tile[64 * 64 * BYTES_PER_PIXEL] __aligned(32);

#define OVERLAY_WIDTH  MIN(200U, PANEL_WIDTH)
#define OVERLAY_HEIGHT MIN(200U, PANEL_HEIGHT)
static uint8_t overlay_buf[OVERLAY_WIDTH * OVERLAY_HEIGHT * 4U] __aligned(32);
static uint8_t overlay_buf2[OVERLAY_WIDTH * OVERLAY_HEIGHT * 4U] __aligned(32);
static uint8_t overlay_rgb565[OVERLAY_WIDTH * OVERLAY_HEIGHT * 2U] __aligned(32);
#define OVERLAY_STRIDE 240U
static uint8_t overlay_padded[OVERLAY_STRIDE * OVERLAY_HEIGHT * 2U] __aligned(32);
static uint8_t overlay_rgb888[OVERLAY_WIDTH * OVERLAY_HEIGHT * 3U] __aligned(32);
static uint8_t overlay_xrgb8888[OVERLAY_WIDTH * OVERLAY_HEIGHT * 4U] __aligned(32);

/*
 * Source frames for the DEFE scaling test.  The frontend reads a YUYV source
 * directly. Reserve an additional slot for a full-screen RGB565 frame
 * retained by DEBE while a separate stream is using the frontend.
 */
static uint16_t scale_src[3][PANEL_WIDTH * PANEL_HEIGHT] __aligned(32);
static const void *scale_fe_src;

/* DEFE write-back test buffer with 32-byte guard bands on both sides and
 * the 32-byte tail padding required by suniv_display_writeback_scaled(). */
#define WB_MAX_BYTES (PANEL_WIDTH * PANEL_HEIGHT * 4U)
static uint8_t wb_guard[WB_GUARD_BYTES + WB_MAX_BYTES + WB_PAD_BYTES +
			WB_GUARD_BYTES] __aligned(32);

#define STRESS_STACK_SIZE 2048U
static K_THREAD_STACK_DEFINE(stress_stack, STRESS_STACK_SIZE);
static struct k_thread stress_thread;
static atomic_t stress_running;
static atomic_t stress_stop;
static uint32_t stress_duration_ms;

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return ((uint16_t)(r >> 3) << 11) | ((uint16_t)(g >> 2) << 5) | (b >> 3);
}

static void set_pixel(uint8_t *dst, size_t index, uint8_t r, uint8_t g, uint8_t b)
{
#if BYTES_PER_PIXEL >= 3
	dst[index * BYTES_PER_PIXEL + 0U] = b;
	dst[index * BYTES_PER_PIXEL + 1U] = g;
	dst[index * BYTES_PER_PIXEL + 2U] = r;
#if BYTES_PER_PIXEL == 4
	dst[index * BYTES_PER_PIXEL + 3U] = 0xff;
#endif
#else
	uint16_t color = rgb565(r, g, b);

	memcpy(&dst[index * 2U], &color, sizeof(color));
#endif
}

#if BYTES_PER_PIXEL == 4
static void set_pixel_argb(uint8_t *dst, size_t index, uint8_t r, uint8_t g,
			   uint8_t b, uint8_t a)
{
	dst[index * 4U + 0U] = b;
	dst[index * 4U + 1U] = g;
	dst[index * 4U + 2U] = r;
	dst[index * 4U + 3U] = a;
}
#endif

static void fill_rgb(uint8_t *dst, size_t count, uint8_t r, uint8_t g, uint8_t b)
{
	for (size_t i = 0U; i < count; i++) {
		set_pixel(dst, i, r, g, b);
	}
}

static void rgb565_decode(uint16_t color, uint8_t *r, uint8_t *g, uint8_t *b)
{
	uint8_t r5 = (color >> 11) & 0x1fU;
	uint8_t g6 = (color >> 5) & 0x3fU;
	uint8_t b5 = color & 0x1fU;

	*r = (r5 << 3) | (r5 >> 2);
	*g = (g6 << 2) | (g6 >> 4);
	*b = (b5 << 3) | (b5 >> 2);
}

static int write_full_frame(const uint8_t *pixels)
{
	struct display_buffer_descriptor desc = {
		.buf_size = sizeof(pattern),
		.width = PANEL_WIDTH,
		.height = PANEL_HEIGHT,
		.pitch = PANEL_WIDTH,
		.frame_incomplete = false,
	};

	return display_write(display, 0, 0, &desc, pixels);
}

static int cmd_partial(const struct shell *sh, size_t argc, char **argv)
{
	struct display_buffer_descriptor desc = {
		.buf_size = sizeof(tile),
		.width = 64,
		.height = 64,
		.pitch = 64,
		.frame_incomplete = false,
	};

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	fill_rgb(tile, 64U * 64U, 255U, 0U, 0U);

	for (uint16_t x = 0U; x + 64U <= PANEL_WIDTH; x += 64U) {
		uint16_t y = (x / 64U) * 64U;
		int ret;

		/* The staircase stops when the next 64-line tile would not fit
		 * the active panel height. */
		if (y + 64U > PANEL_HEIGHT) {
			break;
		}
		ret = display_write(display, x, y, &desc, tile);

		if (ret != 0) {
			shell_error(sh, "partial write at x=%u failed: %d", x, ret);
			return ret;
		}
		k_msleep(20);
	}
	shell_print(sh, "partial writes completed");
	return 0;
}

static int cmd_stats(const struct shell *sh, size_t argc, char **argv)
{
	struct suniv_display_stats stats;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (suniv_display_get_stats(display, &stats) != 0) {
		shell_error(sh, "display stats unavailable");
		return -ENODEV;
	}
	shell_print(sh, "frames=%u swaps=%u vsync=%u vsync_timeouts=%u "
		    "debe_load_timeouts=%u frame_drops=%u dma_copies=%u "
		    "dma_fallbacks=%u brightness=%u blanked=%d",
		    stats.frame_count, stats.swap_count, stats.vsync_count,
		    stats.vsync_timeouts, stats.debe_load_timeouts,
		    stats.frame_drops, stats.dma_copy_count,
		    stats.dma_fallback_count, stats.brightness, stats.blanked);
	return 0;
}

static int cmd_info(const struct shell *sh, size_t argc, char **argv)
{
	struct display_capabilities caps;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!device_is_ready(display)) {
		shell_error(sh, "display is not ready");
		return -ENODEV;
	}
	display_get_capabilities(display, &caps);
	shell_print(sh, "device: %s", display->name);
	shell_print(sh, "resolution: %ux%u format: %s",
		    caps.x_resolution, caps.y_resolution,
		    caps.current_pixel_format == PIXEL_FORMAT_ARGB_8888 ? "ARGB8888" :
		    caps.current_pixel_format == PIXEL_FORMAT_RGB_888 ? "RGB888" : "RGB565");
	shell_print(sh, "screen_info: 0x%x%s", caps.screen_info,
		    (caps.screen_info & SCREEN_INFO_DOUBLE_BUFFER) ?
			    " (double-buffer)" : "");
	shell_print(sh, "framebuffer: %p", display_get_framebuffer(display));
	return 0;
}

static void fill_bars(void)
{
	static const uint8_t colors[][3] = {
		{ 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 0 },
		{ 0, 255, 255 }, { 0, 0, 255 }, { 255, 0, 255 },
		{ 0, 0, 0 },
	};

	for (size_t y = 0U; y < PANEL_HEIGHT; y++) {
		for (size_t x = 0U; x < PANEL_WIDTH; x++) {
			size_t bar = (x * ARRAY_SIZE(colors)) / PANEL_WIDTH;

			set_pixel(pattern, y * PANEL_WIDTH + x,
				  colors[bar][0], colors[bar][1], colors[bar][2]);
		}
	}
}

static int cmd_bars(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	fill_bars();
	int ret = write_full_frame(pattern);

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "colour bars written");
	return 0;
}

static void fill_gradient(void)
{
	size_t half = PANEL_HEIGHT / 2U;

	for (size_t y = 0U; y < PANEL_HEIGHT; y++) {
		for (size_t x = 0U; x < PANEL_WIDTH; x++) {
			uint8_t r, g, b;

			if (y < half) {
				/* Gray ramp: on a 6-bit panel the missing
				 * low bits show as vertical steps unless the
				 * TCON dither stage fills them in. */
				r = g = b = (uint8_t)((x * 255U) /
						      (PANEL_WIDTH - 1U));
			} else {
				/* Hue sweep red -> yellow -> green -> cyan
				 * -> blue -> magenta -> red. */
				uint32_t pos = (uint32_t)(x * 6U * 256U /
							  (PANEL_WIDTH - 1U));
				uint32_t seg = pos / 256U;
				uint32_t frac = pos % 256U;
				uint8_t up = (uint8_t)frac;
				uint8_t down = (uint8_t)(255U - frac);

				if (seg > 5U) {
					seg = 5U;
					up = 255U;
					down = 0U;
				}

				switch (seg) {
				case 0U:
					r = 255U; g = up;   b = 0U;
					break;
				case 1U:
					r = down; g = 255U; b = 0U;
					break;
				case 2U:
					r = 0U;   g = 255U; b = up;
					break;
				case 3U:
					r = 0U;   g = down; b = 255U;
					break;
				case 4U:
					r = up;   g = 0U;   b = 255U;
					break;
				default:
					r = 255U; g = 0U;   b = down;
					break;
				}
			}

			set_pixel(pattern, y * PANEL_WIDTH + x, r, g, b);
		}
	}
}

static int cmd_gradient(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	fill_gradient();
	int ret = write_full_frame(pattern);

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "gradient written: top gray ramp, bottom hue ramp");
	shell_print(sh, "compare with: display_test dither off|on");
	return 0;
}

static int cmd_dither(const struct shell *sh, size_t argc, char **argv)
{
	bool enable;

	if (argc < 2) {
		shell_print(sh, "dither %s",
			    suniv_display_get_dither(display) ? "on" : "off");
		return 0;
	}

	if (strcmp(argv[1], "on") == 0) {
		enable = true;
	} else if (strcmp(argv[1], "off") == 0) {
		enable = false;
	} else {
		shell_error(sh, "usage: display_test dither <on|off>");
		return -EINVAL;
	}

	int ret = suniv_display_set_dither(display, enable);

	if (ret != 0) {
		shell_error(sh, "dither set failed: %d", ret);
		return ret;
	}
	shell_print(sh, "dither %s",
		    suniv_display_get_dither(display) ? "on" : "off");
	return 0;
}

#define SCALE_DEFAULT_WIDTH  320U
#define SCALE_DEFAULT_HEIGHT 240U

static void scale_pattern_rgb(size_t x, size_t y, size_t w, size_t h,
			      uint8_t *r, uint8_t *g, uint8_t *b)
{
	static const uint8_t bars[][3] = {
		{ 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 },
		{ 0, 255, 0 }, { 255, 0, 255 }, { 255, 0, 0 },
		{ 0, 0, 255 }, { 0, 0, 0 },
	};
	size_t bar = (x * ARRAY_SIZE(bars)) / w;

	*r = bars[bar][0];
	*g = bars[bar][1];
	*b = bars[bar][2];

	/* White border plus a 32-pixel grid: edges and thin lines make
	 * scaling artefacts (phase, tap weights, wrong ratio) visible. */
	if (x == 0U || y == 0U || x == w - 1U || y == h - 1U ||
	    (x % 32U) == 0U || (y % 32U) == 0U) {
		*r = 255U;
		*g = 255U;
		*b = 255U;
	}
}

static uint8_t scale_clamp(int value)
{
	return (uint8_t)(value < 0 ? 0 : (value > 255 ? 255 : value));
}

/* BT.601 limited-range YUV, matching the frontend's CSC stage. */
static uint8_t scale_y(uint8_t r, uint8_t g, uint8_t b)
{
	return scale_clamp(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
}

static uint8_t scale_u(uint8_t r, uint8_t g, uint8_t b)
{
	return scale_clamp(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
}

static uint8_t scale_v(uint8_t r, uint8_t g, uint8_t b)
{
	return scale_clamp(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
}

static void scale_fill_rgb565(uint16_t *dst, uint16_t w, uint16_t h)
{
	for (size_t y = 0U; y < h; y++) {
		for (size_t x = 0U; x < w; x++) {
			uint8_t r, g, b;

			scale_pattern_rgb(x, y, w, h, &r, &g, &b);
			dst[y * w + x] = rgb565(r, g, b);
		}
	}
}

static void scale_fill_yuyv(uint8_t *dst, uint16_t w, uint16_t h)
{
	for (size_t y = 0U; y < h; y++) {
		for (size_t x = 0U; x < w; x += 2U) {
			uint8_t r0, g0, b0, r1, g1, b1;
			size_t off = (y * (size_t)w + x) * 2U;

			scale_pattern_rgb(x, y, w, h, &r0, &g0, &b0);
			scale_pattern_rgb(x + 1U, y, w, h, &r1, &g1, &b1);

			/* 4:2:2 shares one chroma pair; average the two
			 * pixels so a bar edge does not pick an arbitrary
			 * hue.  The frontend expects Y0 U0 Y1 V0. */
			dst[off + 0U] = scale_y(r0, g0, b0);
			dst[off + 1U] = scale_u((r0 + r1) / 2U, (g0 + g1) / 2U,
						(b0 + b1) / 2U);
			dst[off + 2U] = scale_y(r1, g1, b1);
			dst[off + 3U] = scale_v((r0 + r1) / 2U, (g0 + g1) / 2U,
						(b0 + b1) / 2U);
		}
	}
}

/* Average the visible pixels of a 2x2 block for 4:2:0 chroma. */
static void scale_avg_rgb(size_t x, size_t y, size_t w, size_t h,
			  uint8_t *r, uint8_t *g, uint8_t *b)
{
	unsigned int sr = 0U, sg = 0U, sb = 0U, n = 0U;

	for (size_t dy = 0U; dy < 2U; dy++) {
		for (size_t dx = 0U; dx < 2U; dx++) {
			uint8_t pr, pg, pb;

			if (x + dx >= w || y + dy >= h) {
				continue;
			}
			scale_pattern_rgb(x + dx, y + dy, w, h, &pr, &pg, &pb);
			sr += pr;
			sg += pg;
			sb += pb;
			n++;
		}
	}
	if (n == 0U) {
		*r = 0U;
		*g = 0U;
		*b = 0U;
		return;
	}
	*r = (uint8_t)(sr / n);
	*g = (uint8_t)(sg / n);
	*b = (uint8_t)(sb / n);
}

static void scale_fill_nv12(uint8_t *dst, uint16_t w, uint16_t h)
{
	uint8_t *y_plane = dst;
	uint8_t *uv_plane = dst + (size_t)w * h;

	for (size_t y = 0U; y < h; y++) {
		for (size_t x = 0U; x < w; x++) {
			uint8_t r, g, b;

			scale_pattern_rgb(x, y, w, h, &r, &g, &b);
			y_plane[y * w + x] = scale_y(r, g, b);
		}
	}
	for (size_t y = 0U; y < h; y += 2U) {
		for (size_t x = 0U; x < w; x += 2U) {
			uint8_t r, g, b;
			size_t off = (y / 2U) * w + x;

			scale_avg_rgb(x, y, w, h, &r, &g, &b);
			uv_plane[off] = scale_u(r, g, b);
			uv_plane[off + 1U] = scale_v(r, g, b);
		}
	}
}

static void scale_fill_i420(uint8_t *dst, uint16_t w, uint16_t h)
{
	size_t cw = w / 2U;
	uint8_t *y_plane = dst;
	uint8_t *u_plane = dst + (size_t)w * h;
	uint8_t *v_plane = u_plane + cw * (h / 2U);

	for (size_t y = 0U; y < h; y++) {
		for (size_t x = 0U; x < w; x++) {
			uint8_t r, g, b;

			scale_pattern_rgb(x, y, w, h, &r, &g, &b);
			y_plane[y * w + x] = scale_y(r, g, b);
		}
	}
	for (size_t y = 0U; y < h; y += 2U) {
		for (size_t x = 0U; x < w; x += 2U) {
			uint8_t r, g, b;
			size_t off = (y / 2U) * cw + x / 2U;

			scale_avg_rgb(x, y, w, h, &r, &g, &b);
			u_plane[off] = scale_u(r, g, b);
			v_plane[off] = scale_v(r, g, b);
		}
	}
}

/*
 * MB32 tile layout: luma in 32x32-pixel tiles, chroma in 32x64-pixel tiles
 * (luma coordinates), tiles left to right and then top to bottom, pixels
 * linear inside each tile.  The chroma tile holds 16 interleaved U,V pairs
 * per row (32 bytes) for 32 rows, covering 32 luma columns and 64 luma rows.
 */
static void scale_fill_nv12_tiled(uint8_t *dst, uint16_t w, uint16_t h,
				  uint32_t pitch)
{
	uint32_t h32 = ROUND_UP((uint32_t)h, 32U);
	uint32_t tiles_per_row = pitch / 32U;
	uint32_t luma_tile_rows = h32 / 32U;
	uint32_t chroma_tile_rows = ROUND_UP(h32, 64U) / 64U;
	uint8_t *y_plane = dst;
	uint8_t *uv_plane = dst + (size_t)pitch * h32;

	for (uint32_t ty = 0U; ty < luma_tile_rows; ty++) {
		for (uint32_t tx = 0U; tx < tiles_per_row; tx++) {
			uint8_t *tile = y_plane +
				((size_t)ty * tiles_per_row + tx) * 1024U;

			for (uint32_t ly = 0U; ly < 32U; ly++) {
				for (uint32_t lx = 0U; lx < 32U; lx++) {
					uint32_t x = tx * 32U + lx;
					uint32_t y = ty * 32U + ly;
					uint8_t v = 16U;

					if (x < w && y < h) {
						uint8_t r, g, b;

						scale_pattern_rgb(x, y, w, h,
								  &r, &g, &b);
						v = scale_y(r, g, b);
					}
					tile[ly * 32U + lx] = v;
				}
			}
		}
	}

	for (uint32_t ty = 0U; ty < chroma_tile_rows; ty++) {
		for (uint32_t tx = 0U; tx < tiles_per_row; tx++) {
			uint8_t *tile = uv_plane +
				((size_t)ty * tiles_per_row + tx) * 1024U;

			for (uint32_t cy = 0U; cy < 32U; cy++) {
				for (uint32_t cx = 0U; cx < 16U; cx++) {
					uint32_t x = tx * 32U + cx * 2U;
					uint32_t y = ty * 64U + cy * 2U;
					uint8_t r, g, b;

					scale_avg_rgb(x, y, w, h, &r, &g, &b);
					tile[cy * 32U + cx * 2U] =
						scale_u(r, g, b);
					tile[cy * 32U + cx * 2U + 1U] =
						scale_v(r, g, b);
				}
			}
		}
	}
}

/* Average the visible pixels of a 2x1 block for 4:2:2 chroma. */
static void scale_avg_rgb_h(size_t x, size_t y, size_t w, size_t h,
			    uint8_t *r, uint8_t *g, uint8_t *b)
{
	unsigned int sr = 0U, sg = 0U, sb = 0U, n = 0U;

	for (size_t dx = 0U; dx < 2U; dx++) {
		uint8_t pr, pg, pb;

		if (x + dx >= w || y >= h) {
			continue;
		}
		scale_pattern_rgb(x + dx, y, w, h, &pr, &pg, &pb);
		sr += pr;
		sg += pg;
		sb += pb;
		n++;
	}
	if (n == 0U) {
		*r = 0U;
		*g = 0U;
		*b = 0U;
		return;
	}
	*r = (uint8_t)(sr / n);
	*g = (uint8_t)(sg / n);
	*b = (uint8_t)(sb / n);
}

static void scale_fill_nv16_tiled(uint8_t *dst, uint16_t w, uint16_t h,
				  uint32_t pitch)
{
	uint32_t h32 = ROUND_UP((uint32_t)h, 32U);
	uint32_t tiles_per_row = pitch / 32U;
	uint32_t tile_rows = h32 / 32U;
	uint8_t *y_plane = dst;
	uint8_t *uv_plane = dst + (size_t)pitch * h32;

	for (uint32_t ty = 0U; ty < tile_rows; ty++) {
		for (uint32_t tx = 0U; tx < tiles_per_row; tx++) {
			uint8_t *tile = y_plane +
				((size_t)ty * tiles_per_row + tx) * 1024U;

			for (uint32_t ly = 0U; ly < 32U; ly++) {
				for (uint32_t lx = 0U; lx < 32U; lx++) {
					uint32_t x = tx * 32U + lx;
					uint32_t y = ty * 32U + ly;
					uint8_t v = 16U;

					if (x < w && y < h) {
						uint8_t r, g, b;

						scale_pattern_rgb(x, y, w, h,
								  &r, &g, &b);
						v = scale_y(r, g, b);
					}
					tile[ly * 32U + lx] = v;
				}
			}
		}
	}

	for (uint32_t ty = 0U; ty < tile_rows; ty++) {
		for (uint32_t tx = 0U; tx < tiles_per_row; tx++) {
			uint8_t *tile = uv_plane +
				((size_t)ty * tiles_per_row + tx) * 1024U;

			for (uint32_t cy = 0U; cy < 32U; cy++) {
				for (uint32_t cx = 0U; cx < 16U; cx++) {
					uint32_t x = tx * 32U + cx * 2U;
					uint32_t y = ty * 32U + cy;
					uint8_t r, g, b;

					scale_avg_rgb_h(x, y, w, h, &r, &g, &b);
					tile[cy * 32U + cx * 2U] =
						scale_u(r, g, b);
					tile[cy * 32U + cx * 2U + 1U] =
						scale_v(r, g, b);
				}
			}
		}
	}
}

static void scale_fit_rect(uint16_t src_w, uint16_t src_h,
			   uint16_t *dst_x, uint16_t *dst_y,
			   uint16_t *dst_w, uint16_t *dst_h)
{
	uint32_t panel_w = PANEL_WIDTH;
	uint32_t panel_h = PANEL_HEIGHT;
	uint32_t w, h;

	/* Keep the source aspect ratio and centre it (letterbox). */
	if (panel_w * src_h <= panel_h * src_w) {
		w = panel_w;
		h = (uint32_t)src_h * panel_w / src_w;
	} else {
		h = panel_h;
		w = (uint32_t)src_w * panel_h / src_h;
	}

	if (w == 0U) {
		w = 1U;
	}
	if (h == 0U) {
		h = 1U;
	}

	*dst_w = (uint16_t)w;
	*dst_h = (uint16_t)h;
	*dst_x = (uint16_t)((panel_w - w) / 2U);
	*dst_y = (uint16_t)((panel_h - h) / 2U);
}

static const char *scale_fmt_name(uint32_t fmt)
{
	switch (fmt) {
	case SUNIV_DISPLAY_FMT_YUYV:
		return "YUYV";
	case SUNIV_DISPLAY_FMT_NV12:
		return "NV12";
	case SUNIV_DISPLAY_FMT_YUV420:
		return "I420";
	case SUNIV_DISPLAY_FMT_NV12_TILED:
		return "NV12-TILED";
	case SUNIV_DISPLAY_FMT_NV16_TILED:
		return "NV16-TILED";
	default:
		return "RGB565";
	}
}

static bool scale_parse_fmt(const char *name, uint32_t *fmt)
{
	if (strcmp(name, "rgb565") == 0) {
		*fmt = SUNIV_DISPLAY_FMT_RGB565;
	} else if (strcmp(name, "yuyv") == 0) {
		*fmt = SUNIV_DISPLAY_FMT_YUYV;
	} else if (strcmp(name, "nv12") == 0) {
		*fmt = SUNIV_DISPLAY_FMT_NV12;
	} else if (strcmp(name, "i420") == 0) {
		*fmt = SUNIV_DISPLAY_FMT_YUV420;
	} else if (strcmp(name, "tiled") == 0) {
		*fmt = SUNIV_DISPLAY_FMT_NV12_TILED;
	} else if (strcmp(name, "nv16t") == 0) {
		*fmt = SUNIV_DISPLAY_FMT_NV16_TILED;
	} else {
		return false;
	}
	return true;
}

static int scale_prepare_source(const struct shell *sh, uint32_t fmt,
				unsigned long src_w, unsigned long src_h,
				struct suniv_display_frame *frame)
{
	uint32_t pitch = 0U;
	uint8_t *buf;
	size_t need;

	if (src_w < 16UL || src_w > 2048UL ||
	    src_h < 16UL || src_h > 2048UL) {
		shell_error(sh, "source must be 16..2048 pixels");
		return -EINVAL;
	}
	if ((fmt == SUNIV_DISPLAY_FMT_YUYV || fmt == SUNIV_DISPLAY_FMT_NV12 ||
	     fmt == SUNIV_DISPLAY_FMT_YUV420) &&
	    ((src_w & 1UL) != 0UL ||
	     (fmt != SUNIV_DISPLAY_FMT_YUYV && (src_h & 1UL) != 0UL))) {
		shell_error(sh, "format requires an even width and height");
		return -EINVAL;
	}

	switch (fmt) {
	case SUNIV_DISPLAY_FMT_NV12:
	case SUNIV_DISPLAY_FMT_YUV420:
		need = (size_t)src_w * src_h * 3U / 2U;
		break;
	case SUNIV_DISPLAY_FMT_NV12_TILED: {
		uint32_t h32 = ROUND_UP((uint32_t)src_h, 32U);

		pitch = ROUND_UP((uint32_t)src_w, 32U);
		need = (size_t)pitch * (h32 + ROUND_UP(h32, 64U) / 2U);
		break;
	}
	case SUNIV_DISPLAY_FMT_NV16_TILED: {
		uint32_t h32 = ROUND_UP((uint32_t)src_h, 32U);

		pitch = ROUND_UP((uint32_t)src_w, 32U);
		need = (size_t)pitch * h32 * 2U;
		break;
	}
	default:
		need = (size_t)src_w * src_h * 2U;
		break;
	}
	if (need > sizeof(scale_src[0])) {
		shell_error(sh, "source %lux%lu needs %zu bytes; test buffer is %zu",
			    src_w, src_h, need, sizeof(scale_src[0]));
		return -EINVAL;
	}

	const void *scan = suniv_display_last_presented(display);

	buf = NULL;
	for (size_t i = 0; i < ARRAY_SIZE(scale_src); i++) {
		if (scale_src[i] != scale_fe_src && scale_src[i] != scan) {
			buf = (uint8_t *)scale_src[i];
			break;
		}
	}
	if (buf == NULL) {
		return -EBUSY;
	}

	switch (fmt) {
	case SUNIV_DISPLAY_FMT_YUYV:
		scale_fill_yuyv(buf, (uint16_t)src_w, (uint16_t)src_h);
		frame->data[0] = buf;
		frame->stride[0] = (uint32_t)src_w * 2U;
		break;
	case SUNIV_DISPLAY_FMT_NV12:
		scale_fill_nv12(buf, (uint16_t)src_w, (uint16_t)src_h);
		frame->data[0] = buf;
		frame->data[1] = buf + (size_t)src_w * src_h;
		frame->stride[0] = (uint32_t)src_w;
		frame->stride[1] = (uint32_t)src_w;
		break;
	case SUNIV_DISPLAY_FMT_YUV420:
		scale_fill_i420(buf, (uint16_t)src_w, (uint16_t)src_h);
		frame->data[0] = buf;
		frame->data[1] = buf + (size_t)src_w * src_h;
		frame->data[2] = buf + (size_t)src_w * src_h +
				 (size_t)(src_w / 2U) * (src_h / 2U);
		frame->stride[0] = (uint32_t)src_w;
		frame->stride[1] = (uint32_t)src_w / 2U;
		frame->stride[2] = (uint32_t)src_w / 2U;
		break;
	case SUNIV_DISPLAY_FMT_NV12_TILED: {
		uint32_t h32 = ROUND_UP((uint32_t)src_h, 32U);

		scale_fill_nv12_tiled(buf, (uint16_t)src_w, (uint16_t)src_h,
				      pitch);
		frame->data[0] = buf;
		frame->data[1] = buf + (size_t)pitch * h32;
		frame->stride[0] = pitch;
		frame->stride[1] = pitch;
		break;
	}
	case SUNIV_DISPLAY_FMT_NV16_TILED: {
		uint32_t h32 = ROUND_UP((uint32_t)src_h, 32U);

		scale_fill_nv16_tiled(buf, (uint16_t)src_w, (uint16_t)src_h,
				      pitch);
		frame->data[0] = buf;
		frame->data[1] = buf + (size_t)pitch * h32;
		frame->stride[0] = pitch;
		frame->stride[1] = pitch;
		break;
	}
	default:
		scale_fill_rgb565((uint16_t *)buf, (uint16_t)src_w,
				  (uint16_t)src_h);
		frame->data[0] = buf;
		frame->stride[0] = (uint32_t)src_w * 2U;
		break;
	}
	frame->fmt = fmt;
	frame->width = (uint16_t)src_w;
	frame->height = (uint16_t)src_h;
	return 0;
}

static int cmd_scale(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t fmt = SUNIV_DISPLAY_FMT_RGB565;
	uint8_t layer = 0U;
	size_t arg = 1U;
	unsigned long src_w = SCALE_DEFAULT_WIDTH;
	unsigned long src_h = SCALE_DEFAULT_HEIGHT;
	struct suniv_display_frame frame = {0};
	struct suniv_display_stats stats;
	uint16_t dst_x, dst_y, dst_w, dst_h;
	int ret;

	if (argc > 1U) {
		uint32_t parsed;

		if (scale_parse_fmt(argv[1], &parsed)) {
			fmt = parsed;
			arg = 2U;
		}
	}

	/* Optional trailing "layer N" selects the DEBE layer fed by DEFE. */
	if (argc >= arg + 2U && strcmp(argv[argc - 2U], "layer") == 0) {
		char *end = NULL;
		unsigned long value = strtoul(argv[argc - 1U], &end, 0);

		if (end == argv[argc - 1U] || *end != '\0' || value > 3UL) {
			shell_error(sh, "invalid layer: %s", argv[argc - 1U]);
			return -EINVAL;
		}
		layer = (uint8_t)value;
		argc -= 2U;
	}

	if (argc == arg + 2U) {
		char *end = NULL;

		src_w = strtoul(argv[arg], &end, 0);
		if (end == argv[arg] || *end != '\0') {
			shell_error(sh, "invalid width: %s", argv[arg]);
			return -EINVAL;
		}
		src_h = strtoul(argv[arg + 1U], &end, 0);
		if (end == argv[arg + 1U] || *end != '\0') {
			shell_error(sh, "invalid height: %s", argv[arg + 1U]);
			return -EINVAL;
		}
	} else if (argc != arg) {
		shell_error(sh, "usage: display_test scale "
			    "[rgb565|yuyv|nv12|i420|tiled|nv16t] "
			    "[width height] [layer N]");
		return -EINVAL;
	}

	if (!device_is_ready(display)) {
		shell_error(sh, "display is not ready");
		return -ENODEV;
	}
	if (fmt == SUNIV_DISPLAY_FMT_RGB565 && layer == 0U &&
	    src_w == (unsigned long)PANEL_WIDTH &&
	    src_h == (unsigned long)PANEL_HEIGHT) {
#if BYTES_PER_PIXEL != 2
		shell_print(sh, "note: source equals panel; RGB565 source goes through DEFE");
#else
		shell_print(sh, "note: source equals panel; RGB565 uses the 1:1 path, not DEFE");
#endif
	}

	ret = scale_prepare_source(sh, fmt, src_w, src_h, &frame);
	if (ret != 0) {
		return ret;
	}

	scale_fit_rect((uint16_t)src_w, (uint16_t)src_h,
		       &dst_x, &dst_y, &dst_w, &dst_h);

	shell_print(sh, "DEFE scale layer=%u %s %lux%lu -> %ux%u+%u+%u",
		    layer, scale_fmt_name(fmt), src_w, src_h,
		    dst_w, dst_h, dst_x, dst_y);

	ret = suniv_display_present_scaled(display, layer, &frame,
					   dst_x, dst_y, dst_w, dst_h);
	if (ret != 0) {
		if (ret == -EAGAIN) {
			shell_error(sh, "display is blanked; run display_test blank off");
		} else if (ret == -ENOMEM) {
			shell_error(sh, "DEFE staging allocation failed; "
				    "increase CONFIG_HEAP_MEM_POOL_SIZE");
		} else if (ret == -ENOTSUP) {
			shell_error(sh, "DEFE unavailable; check CONFIG_DISPLAY_SUNIV_FE");
		} else {
			shell_error(sh, "scale failed: %d", ret);
		}
		return ret;
	}

	if (layer == 0U && BYTES_PER_PIXEL == 2U && fmt == SUNIV_DISPLAY_FMT_RGB565 &&
	    src_w == PANEL_WIDTH && src_h == PANEL_HEIGHT) {
		/* Do not recycle the previous SDRAM address before the swap. */
		ret = suniv_display_wait_presented(display);
		if (ret != 0) {
			return ret;
		}
	} else {
		/* Failed submissions and write-backs never change ownership. */
		scale_fe_src = frame.data[0];
	}
	if (suniv_display_get_stats(display, &stats) == 0) {
		shell_print(sh, "fe_frames=%u conversions=%u errors=%u "
			    "vsync_timeouts=%u debe_load_timeouts=%u",
			    stats.fe_frames, stats.fe_conversions, stats.fe_errors,
			    stats.vsync_timeouts, stats.debe_load_timeouts);
	}
	if (layer == 0U) {
		shell_print(sh, "scaled frame committed; another display command returns to 1:1");
	} else {
		shell_print(sh, "scaled frame committed on layer %u; "
			    "use display_test scale_stop to stop", layer);
	}
	return 0;
}

static bool wb_near_grid(size_t v)
{
	size_t mod = v % 32U;

	return mod < 4U || mod > 28U;
}

static bool wb_pick_sample(size_t src_w, size_t src_h, size_t bar,
			   size_t *sx, size_t *sy)
{
	size_t left = DIV_ROUND_UP(bar * src_w, 8U);
	size_t right = DIV_ROUND_UP((bar + 1U) * src_w, 8U);
	size_t mid = (left + right) / 2U;

	*sy = src_h / 3U;
	while (*sy + 3U < src_h && wb_near_grid(*sy)) {
		(*sy)++;
	}
	if (*sy + 3U >= src_h || wb_near_grid(*sy)) {
		return false;
	}
	for (size_t delta = 0U; delta < right - left; delta++) {
		size_t x = (delta & 1U) ? mid - (delta + 1U) / 2U : mid + delta / 2U;

		if (x >= left + 3U && x + 3U < right && !wb_near_grid(x)) {
			*sx = x;
			return true;
		}
	}
	return false;
}

static int cmd_wb(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t fmt = SUNIV_DISPLAY_FMT_RGB565;
	size_t arg = 1U;
	unsigned long src_w = 160UL, src_h = 120UL;
	unsigned long dst_w, dst_h;
	struct suniv_display_frame frame = {0};
	struct suniv_display_stats stats;
	uint8_t *dst = wb_guard + WB_GUARD_BYTES;
	size_t bytes;
	int guard_ret;
	bool color_ok = true;
	unsigned int samples = 0U;
	size_t tail_overrun = 0U;
	size_t tail_first = 0U;
	size_t wb_len;
	uint32_t t0, elapsed_us;
	int ret;

	if (argc > 1U) {
		uint32_t parsed;

		if (scale_parse_fmt(argv[1], &parsed)) {
			fmt = parsed;
			arg = 2U;
		}
	}
	if (argc == arg + 2U || argc == arg + 4U) {
		char *end = NULL;

		src_w = strtoul(argv[arg], &end, 0);
		if (end == argv[arg] || *end != '\0') {
			shell_error(sh, "invalid width: %s", argv[arg]);
			return -EINVAL;
		}
		src_h = strtoul(argv[arg + 1U], &end, 0);
		if (end == argv[arg + 1U] || *end != '\0') {
			shell_error(sh, "invalid height: %s", argv[arg + 1U]);
			return -EINVAL;
		}
	} else if (argc != arg) {
		shell_error(sh, "usage: display_test wb "
			    "[rgb565|yuyv|nv12|i420|tiled|nv16t] "
			    "[src_w src_h [dst_w dst_h]]");
		return -EINVAL;
	}
	dst_w = src_w;
	dst_h = src_h;
	if (argc == arg + 4U) {
		char *end = NULL;

		dst_w = strtoul(argv[arg + 2U], &end, 0);
		if (end == argv[arg + 2U] || *end != '\0') {
			shell_error(sh, "invalid dst width: %s", argv[arg + 2U]);
			return -EINVAL;
		}
		dst_h = strtoul(argv[arg + 3U], &end, 0);
		if (end == argv[arg + 3U] || *end != '\0') {
			shell_error(sh, "invalid dst height: %s", argv[arg + 3U]);
			return -EINVAL;
		}
	}
	if (dst_w == 0UL || dst_h == 0UL ||
	    dst_w > 1280UL || dst_h > 1280UL) {
		shell_error(sh, "invalid destination dimensions");
		return -EINVAL;
	}
	bytes = (size_t)dst_w * dst_h * 4U;
	wb_len = ROUND_UP(bytes, 32U) + WB_PAD_BYTES;
	if (wb_len > WB_MAX_BYTES + WB_PAD_BYTES) {
		shell_error(sh, "frame too large for test buffer (%zu bytes)",
			    bytes);
		return -EINVAL;
	}
	if (!device_is_ready(display)) {
		shell_error(sh, "display is not ready");
		return -ENODEV;
	}

	ret = scale_prepare_source(sh, fmt, src_w, src_h, &frame);
	if (ret != 0) {
		return ret;
	}

	ret = wb_guard_prepare(wb_guard, wb_len);
	if (ret != 0) {
		shell_error(sh, "guard flush failed: %d", ret);
		return ret;
	}
	shell_print(sh, "DEFE write-back %s %lux%lu -> %lux%lu (%zu bytes)",
		    scale_fmt_name(fmt), src_w, src_h, dst_w, dst_h, bytes);
	t0 = k_cycle_get_32();
	ret = suniv_display_writeback_scaled(display, &frame,
					     (uint16_t)dst_w, (uint16_t)dst_h,
					     dst, wb_len);
	elapsed_us = k_cyc_to_us_floor32(k_cycle_get_32() - t0);
	guard_ret = wb_guard_check(wb_guard, wb_len);
	if (guard_ret != 0) {
		shell_error(sh, "guard=%s error=%d",
			    guard_ret == -EOVERFLOW ? "CORRUPT" : "CACHE_ERROR", guard_ret);
		return guard_ret;
	}
	if (ret != 0) {
		shell_error(sh, "write-back failed: %d", ret);
		return ret;
	}
	for (size_t i = 0U; i < wb_len - bytes; i++) {
		if (dst[bytes + i] != WB_PATTERN) {
			if (tail_overrun == 0U) {
				tail_first = i + 1U;
			}
			tail_overrun = i + 1U;
		}
	}
	shell_print(sh, "guard=ok time=%u us pad_written=%zu first=%zu",
		    elapsed_us,
		    tail_overrun, tail_first);
	for (size_t bar = 0U; bar < 8U; bar++) {
		size_t sx, sy;
		uint8_t er, eg, eb;
		uint32_t exp, word;
		int dr, dg, db, da;

		if (!wb_pick_sample(src_w, src_h, bar, &sx, &sy)) {
			continue;
		}
		size_t dx = DIV_ROUND_CLOSEST(sx * dst_w, src_w);
		size_t dy = DIV_ROUND_CLOSEST(sy * dst_h, src_h);

		if (dx >= dst_w || dy >= dst_h) {
			continue;
		}
		sx = (dx * src_w) / dst_w;
		sy = (dy * src_h) / dst_h;
		if (sx * 8U / src_w != bar || wb_near_grid(sx) || wb_near_grid(sy) ||
		    sx + 3U >= src_w || sy + 3U >= src_h) {
			continue;
		}
		samples++;
		size_t off = dy * (size_t)dst_w + dx;

		scale_pattern_rgb(sx, sy, src_w, src_h, &er, &eg, &eb);
		exp = 0xff000000U | ((uint32_t)er << 16) |
		      ((uint32_t)eg << 8) | eb;
		memcpy(&word, &dst[off * 4U], sizeof(word));
		dr = (int)((word >> 16) & 0xffU) - (int)er;
		dg = (int)((word >> 8) & 0xffU) - (int)eg;
		db = (int)(word & 0xffU) - (int)eb;
		da = (int)((word >> 24) & 0xffU) - 0xff;
		if (dr < -24 || dr > 24 || dg < -24 || dg > 24 ||
		    db < -24 || db > 24 || da < -8 || da > 8) {
			color_ok = false;
		}
		shell_print(sh, "  bar%u src(%zu,%zu)->dst(%zu,%zu) "
			    "got=0x%08x exp=0x%08x",
			    (unsigned int)bar, sx, sy, dx, dy, word, exp);
	}
	if (fmt == SUNIV_DISPLAY_FMT_RGB565 && dst_w == src_w &&
	    dst_h == src_h && src_h > 32UL && src_w > 25UL) {
		size_t off = 32U * (size_t)dst_w + 25U;
		uint32_t grid;

		memcpy(&grid, &dst[off * 4U], sizeof(grid));

		if (grid != 0xffffffffU) {
			color_ok = false;
		}
		shell_print(sh, "  grid(25,32)=0x%08x exp=0xffffffff", grid);
	}
	if (samples != 8U) {
		shell_warn(sh, "guard=ok colors=incomplete coverage=%u/8", samples);
		return -ENODATA;
	}
	shell_print(sh, "guard=ok colors=%s coverage=8/8",
		    color_ok ? "ok" : "MISMATCH");
	if (suniv_display_get_stats(display, &stats) == 0) {
		shell_print(sh, "fe_frames=%u conversions=%u writebacks=%u "
			    "wb_errors=%u fe_errors=%u",
			    stats.fe_frames, stats.fe_conversions,
			    stats.fe_writebacks, stats.fe_writeback_errors,
			    stats.fe_errors);
	}
	return color_ok ? 0 : -EILSEQ;
}

static int cmd_scale_stop(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = suniv_display_scaled_stop(display);
	shell_print(sh, "DEFE stream stop ret=%d", ret);
	return ret;
}

static int cmd_solid(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long color;

	if (argc != 2U) {
		shell_error(sh, "usage: display_test solid <rgb565-hex>");
		return -EINVAL;
	}
	color = strtoul(argv[1], &end, 16);
	if (end == argv[1] || *end != '\0' || color > 0xffffUL) {
		shell_error(sh, "invalid RGB565 value: %s", argv[1]);
		return -EINVAL;
	}
	uint8_t r, g, b;

	rgb565_decode((uint16_t)color, &r, &g, &b);
	fill_rgb(pattern, PANEL_WIDTH * PANEL_HEIGHT, r, g, b);
	int ret = write_full_frame(pattern);

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "solid 0x%04lx written", color);
	return 0;
}

static int cmd_color(const struct shell *sh, size_t argc, char **argv)
{
	if (argc != 4U) {
		shell_error(sh, "usage: display_test color <r> <g> <b>");
		return -EINVAL;
	}
	uint8_t rgb[3];

	for (size_t i = 0U; i < ARRAY_SIZE(rgb); i++) {
		const char *arg = argv[i + 1U];
		unsigned int value = 0U;

		if (*arg == '\0') {
			return -EINVAL;
		}
		for (; *arg != '\0'; arg++) {
			if (*arg < '0' || *arg > '9') {
				shell_error(sh, "expected decimal RGB values in 0..255");
				return -EINVAL;
			}
			value = value * 10U + (*arg - '0');
			if (value > UINT8_MAX) {
				shell_error(sh, "RGB value out of range");
				return -EINVAL;
			}
		}
		rgb[i] = (uint8_t)value;
	}
	fill_rgb(pattern, PANEL_WIDTH * PANEL_HEIGHT, rgb[0], rgb[1], rgb[2]);
	int ret = write_full_frame(pattern);

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "RGB(%s,%s,%s) written", argv[1], argv[2], argv[3]);
	return 0;
}

/*
 * ARGB pixel-alpha test: five equal vertical stripes in one RGB colour with
 * A = 0x00, 0x40, 0x80, 0xc0, 0xff.  The framebuffer readback proves the A
 * byte reached memory; the visible result proves whether DEBE blends it.
 */
static int cmd_alpha(const struct shell *sh, size_t argc, char **argv)
{
#if BYTES_PER_PIXEL == 4
	static const uint8_t alphas[] = { 0x00, 0x40, 0x80, 0xc0, 0xff };
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (size_t y = 0U; y < PANEL_HEIGHT; y++) {
		for (size_t x = 0U; x < PANEL_WIDTH; x++) {
			size_t stripe = (x * ARRAY_SIZE(alphas)) / PANEL_WIDTH;

			set_pixel_argb(pattern, y * PANEL_WIDTH + x, 255U, 0U, 0U,
				       alphas[stripe]);
		}
	}

	ret = write_full_frame(pattern);
	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}

	ret = display_blanking_off(display);
	if (ret != 0) {
		shell_error(sh, "blanking off failed: %d", ret);
		return ret;
	}
	k_msleep(20);

	for (size_t i = 0U; i < ARRAY_SIZE(alphas); i++) {
		struct display_buffer_descriptor desc = {
			.buf_size = 4U,
			.width = 1U,
			.height = 1U,
			.pitch = 1U,
			.frame_incomplete = false,
		};
		uint16_t x = (uint16_t)((i * PANEL_WIDTH) / ARRAY_SIZE(alphas) +
					PANEL_WIDTH / 10U);
		uint8_t pixel[4];
		uint32_t word;

		ret = display_read(display, x, 0U, &desc, pixel);
		if (ret != 0) {
			shell_error(sh, "read back at x=%u failed: %d", x, ret);
			return ret;
		}
		memcpy(&word, pixel, sizeof(word));
		shell_print(sh, "stripe %u x=%u A=0x%02x framebuffer=0x%08x", i, x,
			    alphas[i], (unsigned int)word);
	}

	shell_print(sh, "stripes are RGB(255,0,0), A=00/40/80/c0/ff left to right");
	shell_print(sh, "pixel alpha blended: brightness rises 0..255; ignored: "
		    "all stripes look identical");
	return 0;
#else
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_error(sh, "alpha test needs framebuffer-format = \"argb8888\"");
	return -ENOTSUP;
#endif
}

static int cmd_global_alpha(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t alpha = 0U;
	int ret;

	if (argc == 1U) {
		bool enabled = suniv_display_get_global_alpha(display, &alpha);

		shell_print(sh, "global alpha %s, value %u",
			    enabled ? "on" : "off", alpha);
		return 0;
	}

	/* The test needs a running scanout: DEBE register loads only complete
	 * while the controller is scanning. */
	ret = display_blanking_off(display);
	if (ret != 0) {
		shell_error(sh, "blanking off failed: %d", ret);
		return ret;
	}

	if (strcmp(argv[1], "off") == 0) {
		ret = suniv_display_set_global_alpha(display, false, 255U);
		if (ret != 0) {
			shell_error(sh, "global alpha off failed: %d", ret);
			return ret;
		}
		shell_print(sh, "global alpha off (layer opaque)");
		return 0;
	}

	char *end = NULL;
	unsigned long value = strtoul(argv[1], &end, 10);

	if (end == argv[1] || *end != '\0' || value > 255UL) {
		shell_error(sh, "usage: display_test global_alpha [0..255|off]");
		return -EINVAL;
	}

	ret = suniv_display_set_global_alpha(display, true, (uint8_t)value);
	if (ret != 0) {
		shell_error(sh, "global alpha set failed: %d", ret);
		return ret;
	}

	shell_print(sh, "global alpha on, value %lu (255 opaque, 0 backcolor)",
		    value);
	return 0;
}

static void fill_overlay_solid(uint8_t *buf, uint8_t alpha)
{
	for (size_t i = 0U; i < OVERLAY_WIDTH * OVERLAY_HEIGHT; i++) {
		buf[i * 4U + 0U] = 0U;
		buf[i * 4U + 1U] = 0U;
		buf[i * 4U + 2U] = 0U;
		buf[i * 4U + 3U] = alpha;
	}
}

static void fill_overlay_rgb888(void)
{
	for (size_t y = 0U; y < OVERLAY_HEIGHT; y++) {
		for (size_t x = 0U; x < OVERLAY_WIDTH; x++) {
			size_t index = (y * OVERLAY_WIDTH + x) * 3U;
			bool border = x < 4U || y < 4U ||
				      x >= OVERLAY_WIDTH - 4U ||
				      y >= OVERLAY_HEIGHT - 4U;
			uint8_t value = border ? 0xffU : 0x00U;

			/* B, G, R; black interior, white border. */
			overlay_rgb888[index + 0U] = value;
			overlay_rgb888[index + 1U] = value;
			overlay_rgb888[index + 2U] = value;
		}
	}
}

static void fill_overlay_xrgb8888(void)
{
	for (size_t y = 0U; y < OVERLAY_HEIGHT; y++) {
		for (size_t x = 0U; x < OVERLAY_WIDTH; x++) {
			size_t index = (y * OVERLAY_WIDTH + x) * 4U;
			bool border = x < 4U || y < 4U ||
				      x >= OVERLAY_WIDTH - 4U ||
				      y >= OVERLAY_HEIGHT - 4U;
			uint8_t value = border ? 0x00U : 0xffU;

			/* B, G, R, X; white interior, black border. */
			overlay_xrgb8888[index + 0U] = value;
			overlay_xrgb8888[index + 1U] = value;
			overlay_xrgb8888[index + 2U] = value;
			overlay_xrgb8888[index + 3U] = 0U;
		}
	}
}

static void fill_overlay_padded(void)
{
	for (size_t y = 0U; y < OVERLAY_HEIGHT; y++) {
		for (size_t x = 0U; x < OVERLAY_STRIDE; x++) {
			uint16_t color;

			if (x >= OVERLAY_WIDTH) {
				color = 0xf800U; /* red padding must never be visible */
			} else if (x < 4U || y < 4U ||
				   x >= OVERLAY_WIDTH - 4U ||
				   y >= OVERLAY_HEIGHT - 4U) {
				color = 0xffffU;
			} else {
				color = 0x0000U;
			}

			memcpy(&overlay_padded[(y * OVERLAY_STRIDE + x) * 2U],
			       &color, sizeof(color));
		}
	}
}

static void fill_overlay_rgb565(void)
{
	for (size_t y = 0U; y < OVERLAY_HEIGHT; y++) {
		for (size_t x = 0U; x < OVERLAY_WIDTH; x++) {
			uint16_t color = (x < 4U || y < 4U ||
					  x >= OVERLAY_WIDTH - 4U ||
					  y >= OVERLAY_HEIGHT - 4U) ?
						 0xffffU : 0x0000U;

			memcpy(&overlay_rgb565[(y * OVERLAY_WIDTH + x) * 2U],
			       &color, sizeof(color));
		}
	}
}

static void fill_overlay(void)
{
	for (size_t y = 0U; y < OVERLAY_HEIGHT; y++) {
		for (size_t x = 0U; x < OVERLAY_WIDTH; x++) {
			size_t index = (y * OVERLAY_WIDTH + x) * 4U;
			uint8_t alpha = (uint8_t)((x * 255U) /
						  (OVERLAY_WIDTH - 1U));

			/* B, G, R, A: black with a left-to-right alpha ramp. */
			overlay_buf[index + 0U] = 0U;
			overlay_buf[index + 1U] = 0U;
			overlay_buf[index + 2U] = 0U;
			overlay_buf[index + 3U] = alpha;
		}
	}
}

static int overlay_apply(const struct shell *sh, uint8_t plane, uint16_t x,
			 uint16_t y, uint8_t priority, bool enable,
			 const void *framebuffer)
{
	struct suniv_display_plane_cfg cfg = {
		.framebuffer = framebuffer,
		.x = x,
		.y = y,
		.width = OVERLAY_WIDTH,
		.height = OVERLAY_HEIGHT,
		.stride_px = OVERLAY_WIDTH,
		.format = PIXEL_FORMAT_ARGB_8888,
		.global_alpha = 255U,
		.alpha_enable = false,
		.priority = priority,
		.enable = enable,
	};
	int ret;

	ret = suniv_display_plane_configure(display, plane, &cfg);
	if (ret != 0) {
		shell_error(sh, "plane %u configure failed: %d", plane, ret);
		return ret;
	}

	if (enable) {
		shell_print(sh, "LAYER%u overlay on: black at %ux%u+%u+%u",
			    plane, OVERLAY_WIDTH, OVERLAY_HEIGHT, x, y);
	} else {
		shell_print(sh, "LAYER%u overlay off", plane);
	}
	return 0;
}

static int overlay_show_background(const struct shell *sh)
{
	int ret;

	fill_overlay();
	fill_bars();
	ret = write_full_frame(pattern);
	if (ret != 0) {
		shell_error(sh, "background write failed: %d", ret);
		return ret;
	}

	ret = display_blanking_off(display);
	if (ret != 0) {
		shell_error(sh, "blanking off failed: %d", ret);
	}

	return ret;
}

static int cmd_overlay(const struct shell *sh, size_t argc, char **argv)
{
	static const struct {
		uint16_t x;
		uint16_t y;
		uint8_t priority;
	} multi[] = {
		{ 0U, 0U, 1U },
		{ PANEL_WIDTH - OVERLAY_WIDTH, 0U, 2U },
		{ (PANEL_WIDTH - OVERLAY_WIDTH) / 2U, PANEL_HEIGHT - OVERLAY_HEIGHT, 3U },
	};
	uint32_t plane;
	int ret;

	if (argc == 2U && (strcmp(argv[1], "rgb888") == 0 ||
			  strcmp(argv[1], "xrgb8888") == 0)) {
		bool rgb888 = strcmp(argv[1], "rgb888") == 0;
		struct suniv_display_plane_cfg cfg = {
			.framebuffer = rgb888 ? overlay_rgb888 : overlay_xrgb8888,
			.x = (uint16_t)((PANEL_WIDTH - OVERLAY_WIDTH) / 2U),
			.y = (uint16_t)((PANEL_HEIGHT - OVERLAY_HEIGHT) / 2U),
			.width = OVERLAY_WIDTH,
			.height = OVERLAY_HEIGHT,
			.stride_px = OVERLAY_WIDTH,
			.format = rgb888 ? PIXEL_FORMAT_RGB_888 :
					   PIXEL_FORMAT_XRGB_8888,
			.global_alpha = 255U,
			.alpha_enable = false,
			.priority = 1U,
			.enable = true,
		};

		ret = overlay_show_background(sh);
		if (ret != 0) {
			return ret;
		}
		if (rgb888) {
			fill_overlay_rgb888();
		} else {
			fill_overlay_xrgb8888();
		}
		ret = suniv_display_plane_configure(display, 1U, &cfg);
		if (ret != 0) {
			shell_error(sh, "%s plane configure failed: %d",
				    argv[1], ret);
			return ret;
		}
		shell_print(sh, "LAYER1 %s plane at %ux%u+%u+%u", argv[1],
			    OVERLAY_WIDTH, OVERLAY_HEIGHT, cfg.x, cfg.y);
		return 0;
	}

	if (argc == 2U && strcmp(argv[1], "stride") == 0) {
		struct suniv_display_plane_cfg cfg = {
			.framebuffer = overlay_padded,
			.x = (uint16_t)((PANEL_WIDTH - OVERLAY_WIDTH) / 2U),
			.y = (uint16_t)((PANEL_HEIGHT - OVERLAY_HEIGHT) / 2U),
			.width = OVERLAY_WIDTH,
			.height = OVERLAY_HEIGHT,
			.stride_px = OVERLAY_STRIDE,
			.format = PIXEL_FORMAT_RGB_565,
			.global_alpha = 255U,
			.alpha_enable = false,
			.priority = 1U,
			.enable = true,
		};

		ret = overlay_show_background(sh);
		if (ret != 0) {
			return ret;
		}
		fill_overlay_padded();
		ret = suniv_display_plane_configure(display, 1U, &cfg);
		if (ret != 0) {
			shell_error(sh, "padded plane configure failed: %d", ret);
			return ret;
		}
		shell_print(sh, "LAYER1 RGB565 stride %u for width %u; red padding "
			    "must not appear", OVERLAY_STRIDE, OVERLAY_WIDTH);
		return 0;
	}

	if (argc == 2U && strcmp(argv[1], "rgb565") == 0) {
		struct suniv_display_plane_cfg cfg = {
			.framebuffer = overlay_rgb565,
			.x = (uint16_t)((PANEL_WIDTH - OVERLAY_WIDTH) / 2U),
			.y = (uint16_t)((PANEL_HEIGHT - OVERLAY_HEIGHT) / 2U),
			.width = OVERLAY_WIDTH,
			.height = OVERLAY_HEIGHT,
			.stride_px = OVERLAY_WIDTH,
			.format = PIXEL_FORMAT_RGB_565,
			.global_alpha = 128U,
			.alpha_enable = true,
			.priority = 1U,
			.enable = true,
		};

		ret = overlay_show_background(sh);
		if (ret != 0) {
			return ret;
		}
		fill_overlay_rgb565();
		ret = suniv_display_plane_configure(display, 1U, &cfg);
		if (ret != 0) {
			shell_error(sh, "RGB565 plane configure failed: %d", ret);
			return ret;
		}
		shell_print(sh, "LAYER1 RGB565 black/white border + global alpha "
			    "128 at %ux%u+%u+%u", OVERLAY_WIDTH, OVERLAY_HEIGHT,
			    cfg.x, cfg.y);
		return 0;
	}

	if (argc == 2U && strcmp(argv[1], "priority") == 0) {
		/* Two overlapping planes: the higher-priority one (A=64) must win
		 * in the overlap and show the colour bars through it, while the
		 * lower-priority A=255 plane stays opaque elsewhere. */
		ret = overlay_show_background(sh);
		if (ret != 0) {
			return ret;
		}
		fill_overlay_solid(overlay_buf, 255U);
		fill_overlay_solid(overlay_buf2, 64U);
		uint16_t cx = (PANEL_WIDTH - OVERLAY_WIDTH) / 2U;
		uint16_t cy = (PANEL_HEIGHT - OVERLAY_HEIGHT) / 2U;
		uint16_t dx = MIN(cx, OVERLAY_WIDTH / 5U);
		uint16_t dy = MIN(cy, OVERLAY_HEIGHT / 5U);

		ret = overlay_apply(sh, 1U, cx - dx, cy - dy, 1U, true, overlay_buf);
		if (ret != 0) {
			return ret;
		}
		ret = overlay_apply(sh, 2U, cx + dx, cy + dy, 2U, true, overlay_buf2);
		if (ret != 0) {
			return ret;
		}
		shell_print(sh, "overlap should be lighter "
			    "(plane 2 priority 2 wins)");
		return 0;
	}

	if (argc == 2U && strcmp(argv[1], "multi") == 0) {
		ret = overlay_show_background(sh);
		if (ret != 0) {
			return ret;
		}
		for (size_t i = 0U; i < ARRAY_SIZE(multi); i++) {
			ret = overlay_apply(sh, (uint8_t)(i + 1U), multi[i].x,
					    multi[i].y, multi[i].priority, true,
					    overlay_buf);
			if (ret != 0) {
				return ret;
			}
		}
		shell_print(sh, "three planes enabled with alpha ramp 0..255; "
			    "overlapping regions use the higher priority layer");
		return 0;
	}

	if (argc < 2U || argc > 3U ||
	    (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
		shell_error(sh, "usage: display_test overlay <on|off> [1..3]"
			    " | overlay multi | overlay off all");
		return -EINVAL;
	}

	if (argc == 3U && strcmp(argv[2], "all") == 0 &&
	    strcmp(argv[1], "off") == 0) {
		for (uint8_t p = 1U; p <= 3U; p++) {
			ret = overlay_apply(sh, p, 0U, 0U, 1U, false,
					    overlay_buf);
			if (ret != 0) {
				return ret;
			}
		}
		return 0;
	}

	plane = 1U;
	if (argc == 3U) {
		char *end = NULL;
		unsigned long value = strtoul(argv[2], &end, 10);

		if (end == argv[2] || *end != '\0' || value < 1UL || value > 3UL) {
			shell_error(sh, "plane must be 1..3 or all");
			return -EINVAL;
		}
		plane = (uint32_t)value;
	}

	if (strcmp(argv[1], "on") == 0) {
		ret = overlay_show_background(sh);
		if (ret != 0) {
			return ret;
		}
	}

	return overlay_apply(sh, (uint8_t)plane,
			     (uint16_t)((PANEL_WIDTH - OVERLAY_WIDTH) / 2U),
			     (uint16_t)((PANEL_HEIGHT - OVERLAY_HEIGHT) / 2U),
			     (uint8_t)plane, strcmp(argv[1], "on") == 0,
			     overlay_buf);
}

static int cmd_brightness(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long value;
	int ret;

	if (argc != 2U) {
		shell_error(sh, "usage: display_test brightness <0..255>");
		return -EINVAL;
	}
	value = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || value > 255UL) {
		shell_error(sh, "invalid brightness: %s", argv[1]);
		return -EINVAL;
	}
	ret = display_set_brightness(display, (uint8_t)value);
	if (ret != 0) {
		shell_error(sh, "set_brightness failed: %d", ret);
		return ret;
	}
	shell_print(sh, "brightness: %lu", value);
	return 0;
}

static int cmd_blank(const struct shell *sh, size_t argc, char **argv)
{
	bool on;
	int ret;

	if (argc != 2U || (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
		shell_error(sh, "usage: display_test blank <on|off>");
		return -EINVAL;
	}
	on = strcmp(argv[1], "on") == 0;
	ret = on ? display_blanking_on(display) : display_blanking_off(display);
	if (ret != 0) {
		shell_error(sh, "blanking failed: %d", ret);
		return ret;
	}
	shell_print(sh, "blanking %s", on ? "on" : "off");
	return 0;
}

static void stress_worker(void *p1, void *p2, void *p3)
{
	static const uint8_t colors[][3] = {
		{ 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 255 },
	};
	int64_t end = k_uptime_get() + stress_duration_ms;
	uint32_t i = 0U;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (!atomic_get(&stress_stop) && k_uptime_get() < end) {
		const uint8_t *color = colors[i++ % ARRAY_SIZE(colors)];

		fill_rgb(stress_pattern, PANEL_WIDTH * PANEL_HEIGHT,
			 color[0], color[1], color[2]);
		int ret = write_full_frame(stress_pattern);

		if (ret != 0) {
			printk("stress write failed: %d\n", ret);
		}
		k_msleep(5);
	}
	atomic_set(&stress_running, 0);
}

static int cmd_read(const struct shell *sh, size_t argc, char **argv)
{
	struct display_buffer_descriptor desc = {
		.buf_size = 4U * BYTES_PER_PIXEL,
		.width = 2U,
		.height = 2U,
		.pitch = 2U,
		.frame_incomplete = false,
	};
	uint8_t pixels[4 * BYTES_PER_PIXEL];
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = display_read(display, 0U, 0U, &desc, pixels);
	if (ret != 0) {
		shell_error(sh, "read failed: %d", ret);
		return ret;
	}
#if BYTES_PER_PIXEL == 4
	uint32_t p[4];

	memcpy(p, pixels, sizeof(p));
	shell_print(sh, "pixels: %08x %08x %08x %08x", p[0], p[1], p[2], p[3]);
#elif BYTES_PER_PIXEL == 3
	shell_print(sh, "pixels: %02x%02x%02x %02x%02x%02x %02x%02x%02x %02x%02x%02x",
		    pixels[2], pixels[1], pixels[0], pixels[5], pixels[4],
		    pixels[3], pixels[8], pixels[7], pixels[6], pixels[11],
		    pixels[10], pixels[9]);
#else
	uint16_t p0, p1, p2, p3;

	memcpy(&p0, &pixels[0], sizeof(p0));
	memcpy(&p1, &pixels[2], sizeof(p1));
	memcpy(&p2, &pixels[4], sizeof(p2));
	memcpy(&p3, &pixels[6], sizeof(p3));
	shell_print(sh, "pixels: %04x %04x %04x %04x", p0, p1, p2, p3);
#endif
	return 0;
}

static int cmd_stress(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long ms;

	if (argc != 2U) {
		shell_error(sh, "usage: display_test stress <ms>");
		return -EINVAL;
	}
	ms = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || ms < 100UL || ms > 60000UL) {
		shell_error(sh, "invalid stress duration");
		return -EINVAL;
	}
	if (atomic_cas(&stress_running, 0, 1) == false) {
		shell_error(sh, "stress already running");
		return -EBUSY;
	}
	stress_duration_ms = (uint32_t)ms;
	atomic_set(&stress_stop, 0);
	k_thread_create(&stress_thread, stress_stack,
			K_THREAD_STACK_SIZEOF(stress_stack), stress_worker,
			NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	shell_print(sh, "stress started for %lu ms", ms);
	return 0;
}

static int cmd_clear(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	int ret = display_clear(display);

	if (ret != 0) {
		shell_error(sh, "clear failed: %d", ret);
		return ret;
	}
	shell_print(sh, "cleared");
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(display_test_cmds,
	SHELL_CMD(info, NULL, "Show display capabilities", cmd_info),
	SHELL_CMD(stats, NULL, "Show VSYNC/frame counters", cmd_stats),
	SHELL_CMD(bars, NULL, "Draw colour bars", cmd_bars),
	SHELL_CMD(gradient, NULL, "Draw gray and hue gradients", cmd_gradient),
	SHELL_CMD_ARG(dither, NULL, "TCON dither: dither [on|off]",
		      cmd_dither, 1, 1),
	SHELL_CMD_ARG(scale, NULL,
		      "DEFE scaling test: scale [rgb565|yuyv|nv12|i420|tiled|nv16t] "
		      "[width height] [layer N]",
		      cmd_scale, 1, 5),
	SHELL_CMD(scale_stop, NULL, "Stop the DEFE stream", cmd_scale_stop),
	SHELL_CMD_ARG(wb, NULL,
		      "DEFE write-back test: wb "
		      "[rgb565|yuyv|nv12|i420|tiled|nv16t] "
		      "[src_w src_h [dst_w dst_h]]",
		      cmd_wb, 1, 5),
	SHELL_CMD(partial, NULL, "Write 64x64 partial updates", cmd_partial),
	SHELL_CMD_ARG(solid, NULL, "Fill with RGB565: solid <hex>", cmd_solid, 2, 0),
	SHELL_CMD_ARG(color, NULL, "Fill with RGB: color <r> <g> <b>", cmd_color, 4, 0),
	SHELL_CMD(alpha, NULL, "ARGB pixel-alpha stripes (A=00/40/80/c0/ff)",
		  cmd_alpha),
	SHELL_CMD_ARG(global_alpha, NULL,
		      "Global layer alpha: global_alpha [0..255|off]",
		      cmd_global_alpha, 1, 1),
	SHELL_CMD_ARG(overlay, NULL,
		      "Black overlay: overlay <on|off> [1..3] | off all | multi",
		      cmd_overlay, 2, 1),
	SHELL_CMD_ARG(brightness, NULL, "Set brightness: brightness <0..255>",
		      cmd_brightness, 2, 0),
	SHELL_CMD_ARG(blank, NULL, "Blanking: blank <on|off>", cmd_blank, 2, 0),
	SHELL_CMD_ARG(stress, NULL, "Continuous full-frame refresh: stress <ms>",
		      cmd_stress, 2, 0),
	SHELL_CMD(read, NULL, "Read a 2x2 pixel block", cmd_read),
	SHELL_CMD(clear, NULL, "Clear the screen", cmd_clear),
	SHELL_SUBCMD_SET_END
);

SHELL_CMD_REGISTER(display_test, &display_test_cmds,
		   "Suniv RGB display test", NULL);

int main(void)
{
	printk("Suniv RGB display test\n");
	printk("Commands: display_test info|stats|bars|gradient|dither|scale|"
	       "scale_stop|wb|partial|solid|color|alpha|global_alpha|overlay|"
	       "brightness|blank|stress|read|clear\n");

	if (!device_is_ready(display)) {
		printk("display is not ready\n");
		return 0;
	}
#if HAS_BACKLIGHT
	/* Zephyr display drivers start blanked.  Keep it blanked while the
	 * initial frame is written so content retention can be checked. */
	memset(pattern, 0, sizeof(pattern));
	(void)write_full_frame(pattern);
	printk("black frame written while blanked; use display_test blank off\n");
#else
	/* The backlight is hardwired on, so the panel is already lit: draw the
	 * colour bars and unblank immediately to give a visible boot frame. */
	fill_bars();
	if (write_full_frame(pattern) != 0 || display_blanking_off(display) != 0) {
		printk("initial colour bars failed; use display_test bars\n");
	} else {
		printk("colour bars shown\n");
	}
#endif

	app_watchdog_run();
	return 0;
}
