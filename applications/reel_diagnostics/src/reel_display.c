/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Reel display and backlight diagnostics. Query suniv scanout statistics
 * for state and use the standard display API for all hardware changes.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/atomic.h>

#include "reel_backend.h"
#include "reel_internal.h"

#if IS_ENABLED(CONFIG_DISPLAY_SUNIV) && DT_HAS_CHOSEN(zephyr_display)
#define REEL_HAS_DISPLAY 1

#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define PANEL_WIDTH ((size_t)DT_PROP(DISPLAY_NODE, width))
#define PANEL_HEIGHT ((size_t)DT_PROP(DISPLAY_NODE, height))
#define FRAME_BPP (2U + DT_ENUM_IDX_OR(DISPLAY_NODE, framebuffer_format, 0))
#define FRAME_BYTES (PANEL_WIDTH * PANEL_HEIGHT * FRAME_BPP)

static const struct device *const display_dev = DEVICE_DT_GET(DISPLAY_NODE);
static uint8_t frame[FRAME_BYTES] __aligned(32);

/* Keep CLI and UI brightness or blanking changes out of the quick test's
 * read/write pair. The display driver serializes individual calls only.
 */
static K_MUTEX_DEFINE(backlight_lock);

#else
#define REEL_HAS_DISPLAY 0
#endif

#if REEL_HAS_DISPLAY && IS_ENABLED(CONFIG_DISPLAY_SUNIV_BACKLIGHT) && \
	DT_NODE_HAS_PROP(DISPLAY_NODE, backlight)
#define REEL_HAS_BACKLIGHT 1
static const struct device *const backlight_dev =
	DEVICE_DT_GET(DT_PHANDLE(DISPLAY_NODE, backlight));
#else
#define REEL_HAS_BACKLIGHT 0
#endif

static uint8_t format_bpp(enum display_pixel_format format)
{
	switch (format) {
	case PIXEL_FORMAT_RGB_565:
		return 2U;
	case PIXEL_FORMAT_RGB_888:
		return 3U;
	case PIXEL_FORMAT_ARGB_8888:
		return 4U;
	default:
		return 0U;
	}
}

void reel_cap_display(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "display" };

#if REEL_HAS_DISPLAY
	if (!device_is_ready(display_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "display device not ready";
		cap->device = display_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = display_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_DISPLAY_SUNIV not enabled";
#endif
}

void reel_cap_backlight(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "backlight" };

#if REEL_HAS_BACKLIGHT
	if (!device_is_ready(backlight_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "backlight device not ready";
		cap->device = backlight_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = backlight_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "display backlight not configured";
#endif
}

#if REEL_HAS_DISPLAY

static int fill_frame(uint8_t r, uint8_t g, uint8_t b, uint8_t bpp)
{
	if (bpp == 2U) {
		uint16_t color = ((uint16_t)(r >> 3) << 11) |
				 ((uint16_t)(g >> 2) << 5) | (b >> 3);

		for (size_t i = 0U; i < PANEL_WIDTH * PANEL_HEIGHT; i++) {
			memcpy(&frame[i * 2U], &color, sizeof(color));
		}
	} else {
		for (size_t i = 0U; i < PANEL_WIDTH * PANEL_HEIGHT; i++) {
			uint8_t *pixel = &frame[i * bpp];

			pixel[0] = b;
			pixel[1] = g;
			pixel[2] = r;
			if (bpp == 4U) {
				pixel[3] = 0xff;
			}
		}
	}

	return 0;
}

static int write_frame(uint8_t bpp)
{
	struct display_buffer_descriptor desc = {
		.buf_size = PANEL_WIDTH * PANEL_HEIGHT * bpp,
		.width = PANEL_WIDTH,
		.height = PANEL_HEIGHT,
		.pitch = PANEL_WIDTH,
		.frame_incomplete = false,
	};
	int ret;

	ret = display_write(display_dev, 0U, 0U, &desc, frame);
	if (ret != 0) {
		return ret;
	}

	return display_blanking_off(display_dev);
}
#endif /* REEL_HAS_DISPLAY */

int reel_display_get_info(struct reel_display_info *out)
{
#if REEL_HAS_DISPLAY
	struct display_capabilities caps;
	struct suniv_display_stats stats;

	if (out == NULL) {
		return -EINVAL;
	}
	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}

	display_get_capabilities(display_dev, &caps);
	out->width = caps.x_resolution;
	out->height = caps.y_resolution;
	out->bytes_per_pixel = format_bpp(caps.current_pixel_format);
	out->brightness = 0U;
	out->blanked = false;

	if (suniv_display_get_stats(display_dev, &stats) == 0) {
		out->brightness = stats.brightness;
		out->blanked = stats.blanked;
	}

	return out->bytes_per_pixel == 0U ? -ENOTSUP : 0;
#else
	ARG_UNUSED(out);
	return -ENOTSUP;
#endif
}

int reel_display_get_stats(struct reel_display_stats *out)
{
#if REEL_HAS_DISPLAY
	struct suniv_display_stats stats;

	if (out == NULL) {
		return -EINVAL;
	}
	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}
	if (suniv_display_get_stats(display_dev, &stats) != 0) {
		return -ENODEV;
	}

	out->frames = stats.frame_count;
	out->swaps = stats.swap_count;
	out->vsync = stats.vsync_count;
	out->vsync_timeouts = stats.vsync_timeouts;
	out->debe_load_timeouts = stats.debe_load_timeouts;
	out->frame_drops = stats.frame_drops;
	out->dma_copies = stats.dma_copy_count;
	out->dma_fallbacks = stats.dma_fallback_count;
	out->blanked = stats.blanked;

	return 0;
#else
	ARG_UNUSED(out);
	return -ENOTSUP;
#endif
}

static atomic_t ui_active;

void reel_display_set_ui_active(bool active)
{
	atomic_set(&ui_active, active);
}

int reel_display_fill(uint8_t r, uint8_t g, uint8_t b)
{
#if REEL_HAS_DISPLAY
	struct display_capabilities caps;
	uint8_t bpp;

	if (atomic_get(&ui_active)) {
		return -EBUSY;
	}
	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}

	display_get_capabilities(display_dev, &caps);
	bpp = format_bpp(caps.current_pixel_format);
	if (bpp == 0U) {
		return -ENOTSUP;
	}

	fill_frame(r, g, b, bpp);
	return write_frame(bpp);
#else
	ARG_UNUSED(r);
	ARG_UNUSED(g);
	ARG_UNUSED(b);
	return -ENOTSUP;
#endif
}

int reel_display_fill_bars(void)
{
#if REEL_HAS_DISPLAY
	static const uint8_t colors[][3] = {
		{ 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 0 },
		{ 0, 255, 255 }, { 0, 0, 255 }, { 255, 0, 255 },
		{ 0, 0, 0 },
	};
	struct display_capabilities caps;
	struct display_buffer_descriptor desc;
	uint8_t bpp;

	if (atomic_get(&ui_active)) {
		return -EBUSY;
	}
	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}

	display_get_capabilities(display_dev, &caps);
	bpp = format_bpp(caps.current_pixel_format);
	if (bpp == 0U) {
		return -ENOTSUP;
	}

	for (size_t y = 0U; y < PANEL_HEIGHT; y++) {
		for (size_t x = 0U; x < PANEL_WIDTH; x++) {
			size_t bar = (x * ARRAY_SIZE(colors)) / PANEL_WIDTH;
			uint8_t *pixel = &frame[(y * PANEL_WIDTH + x) * bpp];

			if (bpp == 2U) {
				uint16_t color =
					((uint16_t)(colors[bar][0] >> 3) << 11) |
					((uint16_t)(colors[bar][1] >> 2) << 5) |
					(colors[bar][2] >> 3);

				memcpy(pixel, &color, sizeof(color));
			} else {
				pixel[0] = colors[bar][2];
				pixel[1] = colors[bar][1];
				pixel[2] = colors[bar][0];
				if (bpp == 4U) {
					pixel[3] = 0xff;
				}
			}
		}
	}

	desc = (struct display_buffer_descriptor){
		.buf_size = PANEL_WIDTH * PANEL_HEIGHT * bpp,
		.width = PANEL_WIDTH,
		.height = PANEL_HEIGHT,
		.pitch = PANEL_WIDTH,
		.frame_incomplete = false,
	};

	if (display_write(display_dev, 0U, 0U, &desc, frame) != 0) {
		return -EIO;
	}

	return display_blanking_off(display_dev);
#else
	return -ENOTSUP;
#endif
}

int reel_display_read(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
		      uint8_t *buf, size_t len)
{
#if REEL_HAS_DISPLAY
	struct display_capabilities caps;
	struct display_buffer_descriptor desc;
	uint8_t bpp;

	if (buf == NULL || w == 0U || h == 0U) {
		return -EINVAL;
	}
	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}

	display_get_capabilities(display_dev, &caps);
	bpp = format_bpp(caps.current_pixel_format);
	if (bpp == 0U) {
		return -ENOTSUP;
	}
	if ((uint32_t)x + w > caps.x_resolution ||
	    (uint32_t)y + h > caps.y_resolution ||
	    len < (size_t)w * h * bpp) {
		return -EINVAL;
	}

	desc = (struct display_buffer_descriptor){
		.buf_size = (size_t)w * h * bpp,
		.width = w,
		.height = h,
		.pitch = w,
		.frame_incomplete = false,
	};

	return display_read(display_dev, x, y, &desc, buf);
#else
	ARG_UNUSED(x);
	ARG_UNUSED(y);
	ARG_UNUSED(w);
	ARG_UNUSED(h);
	ARG_UNUSED(buf);
	ARG_UNUSED(len);
	return -ENOTSUP;
#endif
}

int reel_display_set_brightness(uint8_t brightness)
{
#if REEL_HAS_DISPLAY
	int ret;

	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}

	k_mutex_lock(&backlight_lock, K_FOREVER);
	ret = display_set_brightness(display_dev, brightness);
	k_mutex_unlock(&backlight_lock);
	return ret;
#else
	ARG_UNUSED(brightness);
	return -ENOTSUP;
#endif
}

int reel_display_blank(bool on)
{
#if REEL_HAS_DISPLAY
	int ret;

	if (atomic_get(&ui_active)) {
		return -EBUSY;
	}
	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}

	k_mutex_lock(&backlight_lock, K_FOREVER);
	ret = on ? display_blanking_on(display_dev) : display_blanking_off(display_dev);
	k_mutex_unlock(&backlight_lock);
	return ret;
#else
	ARG_UNUSED(on);
	return -ENOTSUP;
#endif
}

int reel_quick_display(const char **detail)
{
#if REEL_HAS_DISPLAY
	struct display_capabilities caps;
	struct reel_display_stats stats;
	uint8_t pixels[2 * 2 * FRAME_BPP];
	int ret;

	if (!device_is_ready(display_dev)) {
		*detail = "display device not ready";
		return -ENODEV;
	}

	display_get_capabilities(display_dev, &caps);
	if (caps.x_resolution != PANEL_WIDTH || caps.y_resolution != PANEL_HEIGHT) {
		*detail = "panel resolution does not match devicetree";
		return -EIO;
	}
	if (display_get_framebuffer(display_dev) == NULL) {
		*detail = "framebuffer not allocated";
		return -EIO;
	}

	ret = reel_display_read(0U, 0U, 2U, 2U, pixels, sizeof(pixels));
	if (ret != 0) {
		*detail = "framebuffer read failed";
		return ret;
	}

	ret = reel_display_get_stats(&stats);
	if (ret != 0) {
		*detail = "display statistics unavailable";
		return ret;
	}

	*detail = "capabilities, framebuffer, 2x2 read and stats OK";
	return 0;
#else
	*detail = "CONFIG_DISPLAY_SUNIV not enabled";
	return -ENOTSUP;
#endif
}

int reel_quick_backlight(const char **detail)
{
#if REEL_HAS_BACKLIGHT
	struct suniv_display_stats stats;
	int ret;

	if (!device_is_ready(backlight_dev)) {
		*detail = "backlight device not ready";
		return -ENODEV;
	}

	if (!device_is_ready(display_dev)) {
		*detail = "display not ready";
		return -ENODEV;
	}

	k_mutex_lock(&backlight_lock, K_FOREVER);
	ret = suniv_display_get_stats(display_dev, &stats);
	if (ret != 0) {
		*detail = "display state unavailable";
	} else if (stats.blanked) {
		/* The standard setter would only cache the value while blanked. */
		*detail = "display blanked, PWM test skipped";
		ret = -ENOTSUP;
	} else {
		ret = display_set_brightness(display_dev, stats.brightness);
		*detail = ret == 0 ? "brightness write accepted" :
				     "backlight brightness write failed";
	}
	k_mutex_unlock(&backlight_lock);
	return ret;
#else
	*detail = "display backlight not configured";
	return -ENOTSUP;
#endif
}
