/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the video application.
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/video/suniv_ve.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/crc.h>

#include "video_common.h"

const struct device *video_ve_dev(void)
{
	static const struct device *const dev =
		DEVICE_DT_GET(DT_NODELABEL(ve));

	return dev;
}

const struct device *video_display_dev(void)
{
	static const struct device *const dev =
		DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

	return dev;
}

const char *video_output_name(uint8_t output)
{
	switch (output) {
	case SUNIV_VE_JPEG_OUT_NV12_TILED:
		return "NV12-tiled";
	case SUNIV_VE_JPEG_OUT_NV16_TILED:
		return "NV16-tiled";
	default:
		return "?";
	}
}

const char *video_subsampling_name(uint8_t subsampling)
{
	switch (subsampling) {
	case SUNIV_VE_JPEG_SUB_420:
		return "4:2:0";
	case SUNIV_VE_JPEG_SUB_422:
		return "4:2:2";
	case SUNIV_VE_JPEG_SUB_444:
		return "4:4:4";
	case SUNIV_VE_JPEG_SUB_422T:
		return "4:2:2T";
	default:
		return "?";
	}
}

void video_fit_rect(uint16_t src_w, uint16_t src_h,
		    uint16_t *dst_x, uint16_t *dst_y,
		    uint16_t *dst_w, uint16_t *dst_h)
{
	uint32_t panel_w = VIDEO_PANEL_WIDTH;
	uint32_t panel_h = VIDEO_PANEL_HEIGHT;
	uint32_t w;
	uint32_t h;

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

uint32_t video_cycles_to_us(uint32_t cycles)
{
	uint32_t hz = sys_clock_hw_cycles_per_sec();

	return hz != 0U ? (uint32_t)((uint64_t)cycles * 1000000ULL / hz) : 0U;
}

uint32_t video_crc32(const void *data, size_t len)
{
	return crc32_ieee(data, len);
}

static atomic_t output_owned;

bool video_output_claim(void)
{
	return atomic_cas(&output_owned, 0, 1);
}

void video_output_release(void)
{
	atomic_clear(&output_owned);
}
