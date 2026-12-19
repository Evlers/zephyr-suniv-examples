/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * AVC access units, picture reordering and display write-back.
 */

#ifndef MP4_VIDEO_H_
#define MP4_VIDEO_H_

#include "mp4_reader.h"
#include "mp4_player.h"

struct mp4_picture {
	int64_t pts;
	bool ready;
	uint8_t discarded;
	uint32_t wb_us;
};

/**
 * @brief Initialize a fresh AVC session at a random access point.
 *
 * @param[in] track Selected video track with one SPS and PPS.
 * @param[in] mode Presentation or write-back mode.
 * @param[out] writeback True when the selected path converts pictures to XRGB.
 *
 * @return Zero or a negative decoder error.
 */
int mp4_video_reset(const struct mp4_track *track, enum mp4_mode mode, bool *writeback);

/**
 * @brief Decode one access unit and prepare any output for presentation.
 *
 * @param[in] packet Buffered sample or NULL to drain.
 * @param[out] picture Discard count, output availability and presentation timestamp.
 *
 * @retval 0 Picture consumed or buffered.
 * @retval -ENODATA Drain complete or required reference missing.
 * @return Other negative decoder or display error.
 */
int mp4_video_decode(const struct mp4_packet *packet, struct mp4_picture *picture);

/**
 * @brief Present the decoded picture or calculate the cumulative CRC.
 *
 * @param[in,out] crc Running IEEE CRC-32, or NULL to display.
 *
 * @return Zero or a negative display error.
 */
int mp4_video_output(uint32_t *crc);

/**
 * @brief Stop scaled scanout and detach the overlay before buffer reuse.
 *
 * @return Zero or a negative display error.
 */
int mp4_video_detach(void);
#endif
