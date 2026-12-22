/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Decoded video picture shared by the decoder, presenter and player.
 */

#ifndef VIDEO_PLAYER_PICTURE_H_
#define VIDEO_PLAYER_PICTURE_H_

#include <stdbool.h>
#include <stdint.h>

struct video_buffer;

struct picture {
	const uint8_t *y;
	const uint8_t *uv;
	uint32_t pitch;
	bool full_range;
	bool writeback_ready;
	int64_t pts;
	/* Movie presentation time in microseconds after edit list mapping. */
	int64_t media_us;
	struct video_buffer *lease;
};

#endif /* VIDEO_PLAYER_PICTURE_H_ */
