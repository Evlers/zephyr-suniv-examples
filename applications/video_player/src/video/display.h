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
 * @brief Prepare a centered aspect-preserving image.
 *
 * @param width Visible image width in pixels.
 * @param height Visible image height in pixels.
 * @param[out] wb True for write-back to panel-sized buffers.
 *
 * @retval 0 Display ready.
 * @return Negative errno on display error.
 */
int screen_open(uint32_t width, uint32_t height, bool *wb);

/**
 * @brief Present a picture and wait for the display latch.
 *
 * @param pic Acquired decoder picture.
 *
 * @retval 0 Previous picture can be released.
 * @return Negative errno on display failure.
 */
int screen_show(const struct picture *pic);

/**
 * @brief Read the most recent vertical blanking edge.
 *
 * @param[out] period Refresh period in CPU cycles.
 *
 * @return Cycle counter at the last edge.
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
