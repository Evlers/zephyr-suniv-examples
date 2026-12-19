/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the video application.
 */

#ifndef VIDEO_COMMON_H_
#define VIDEO_COMMON_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>

#define VIDEO_DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define VIDEO_PANEL_WIDTH ((uint32_t)DT_PROP(VIDEO_DISPLAY_NODE, width))
#define VIDEO_PANEL_HEIGHT ((uint32_t)DT_PROP(VIDEO_DISPLAY_NODE, height))

/**
 * @brief Return the VE device from devicetree.
 *
 * @return VE device pointer.
 */
const struct device *video_ve_dev(void);

/**
 * @brief Return the display device from the chosen devicetree node.
 *
 * @return Display device pointer.
 */
const struct device *video_display_dev(void);

/**
 * @brief Return a printable name for a VE JPEG output layout.
 *
 * @param output SUNIV_VE_JPEG_OUT_* layout identifier.
 *
 * @return Static layout name or "?" for an unknown value.
 */
const char *video_output_name(uint8_t output);

/**
 * @brief Return a printable name for a JPEG chroma subsampling mode.
 *
 * @param subsampling SUNIV_VE_JPEG_SUB_* value.
 *
 * @return Static subsampling name or "?" for an unknown value.
 */
const char *video_subsampling_name(uint8_t subsampling);

/**
 * @brief Fit a source frame into the panel while preserving aspect ratio.
 *
 * @param src_w Source width in pixels.
 * @param src_h Source height in pixels.
 * @param[out] dst_x Horizontal offset on the panel.
 * @param[out] dst_y Vertical offset on the panel.
 * @param[out] dst_w Scaled width in pixels.
 * @param[out] dst_h Scaled height in pixels.
 */
void video_fit_rect(uint16_t src_w, uint16_t src_h,
		    uint16_t *dst_x, uint16_t *dst_y,
		    uint16_t *dst_w, uint16_t *dst_h);

/**
 * @brief Convert CPU cycle counts to microseconds.
 *
 * @param cycles Cycle count from k_cycle_get_32().
 *
 * @return Equivalent microseconds, or zero if the clock rate is unknown.
 */
uint32_t video_cycles_to_us(uint32_t cycles);

/**
 * @brief Compute an IEEE CRC-32 over a buffer.
 *
 * @param data Input buffer.
 * @param len Input length in bytes.
 *
 * @return IEEE CRC-32 value.
 */
uint32_t video_crc32(const void *data, size_t len);

/**
 * @brief Reserve the shared display and media source for one playback job.
 *
 * @retval true The caller acquired exclusive access.
 * @retval false Output is already in use.
 */
bool video_output_claim(void);

/**
 * @brief Release the shared display and media source after cleanup.
 */
void video_output_release(void);

#endif /* VIDEO_COMMON_H_ */
