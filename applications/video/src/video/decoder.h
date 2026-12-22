/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * AVC decoder ownership and Zephyr video buffer queue interface.
 */

#ifndef VIDEO_PLAYER_DECODER_H_
#define VIDEO_PLAYER_DECODER_H_

#include <stdint.h>

#include "picture.h"

struct mp4_packet;
struct mp4_track;

/**
 * @brief Negotiate AVC input and two read-only output surfaces.
 *
 * @param track MP4 video track including SPS and PPS.
 *
 * @retval 0 Decoder started.
 * @return Negative errno on format, allocation or stream failure.
 */
int decoder_open(const struct mp4_track *track);

/**
 * @brief Submit one packet and reclaim its input buffer.
 *
 * @param packet MP4 access unit in an exclusive writable reader slot, or NULL for end of stream.
 * @param[out] discarded Number of older pictures discarded by this packet.
 *
 * @retval 0 Packet accepted and consumed.
 * @return Negative errno on malformed input or queue error. Stop before reusing the slot.
 */
int decoder_submit(const struct mp4_packet *packet, uint8_t *discarded);

/**
 * @brief Fetch a picture in presentation order.
 *
 * @param[out] pic Valid on success until recycled or stopped.
 *
 * @retval 0 Picture delivered.
 * @retval -EAGAIN More input is needed.
 * @retval -ENODATA End of stream with all pictures accounted for.
 * @return Negative errno on failure.
 */
int decoder_next(struct picture *pic);

/**
 * @brief Return a picture once scanout no longer uses it.
 *
 * @param[in,out] pic Acquired picture or an empty slot.
 *
 * @retval 0 Picture retired.
 * @return Negative errno on queue failure.
 */
int decoder_recycle(struct picture *pic);

/**
 * @brief Stop both queues after the display has detached.
 *
 * @retval 0 All imported buffers reclaimed.
 * @return Negative errno if ownership cannot be recovered.
 */
int decoder_close(void);

#endif /* VIDEO_PLAYER_DECODER_H_ */
