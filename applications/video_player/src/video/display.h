/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Panel presentation interface for decoded pictures.
 */

#ifndef VIDEO_PLAYER_DISPLAY_H_
#define VIDEO_PLAYER_DISPLAY_H_

#include <stdbool.h>
#include <stdint.h>

#include "picture.h"

/**
 * @brief Prepare a centered picture while preserving its aspect ratio.
 *
 * @param width Visible image width in pixels.
 * @param height Visible image height in pixels.
 * @param[out] wb True if the display will use RGB write-back.
 *
 * @retval 0 The display is ready.
 * @retval -ENODEV The display device is unavailable.
 * @retval -EINVAL The display is already open or a dimension is zero.
 * @return Other negative errno values from the display driver.
 */
int screen_open(uint32_t width, uint32_t height, bool *wb);

/**
 * @brief Convert a picture into the inactive RGB buffer.
 *
 * Wait for the previous presentation to complete before calling this function.
 * Preparing another picture replaces the pending contents of the inactive buffer.
 *
 * @param[in,out] pic Acquired picture marked ready after successful write-back.
 *
 * @retval 0 The picture is ready or direct scanout requires no conversion.
 * @return A negative errno if write-back fails.
 */
int screen_prepare(struct picture *pic);

/**
 * @brief Present a picture and wait for the display latch.
 *
 * @param[in,out] pic Acquired decoder picture, optionally prepared in advance.
 *
 * @retval 0 Previous picture can be released.
 * @return Negative errno on display failure.
 */
int screen_show(struct picture *pic);

/**
 * @brief Read the most recent VSYNC timestamp.
 *
 * @param[out] period Refresh period in system clock cycles, or zero if unknown.
 *
 * @return The 32-bit cycle count at the last VSYNC edge.
 */
uint32_t screen_edge(uint32_t *period);

/**
 * @brief Fence both display routes before releasing decoder storage.
 *
 * @retval 0 No active scanout of application buffers.
 * @return Negative errno if detachment failed.
 */
int screen_close(void);

#endif /* VIDEO_PLAYER_DISPLAY_H_ */
