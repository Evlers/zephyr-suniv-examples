/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Video player control, decoder ownership and display interfaces.
 */

#ifndef VIDEO_PLAYER_H_
#define VIDEO_PLAYER_H_

#include <zephyr/kernel.h>
#include <zephyr/media/mp4.h>

struct mp4_packet;

struct picture {
	const uint8_t *y;
	const uint8_t *uv;
	uint32_t pitch;
	bool full_range;
	int64_t pts;
	struct video_buffer *lease;
};

enum command {
	PLAYER_PAUSE,
	PLAYER_RESUME,
	PLAYER_SEEK,
	PLAYER_STOP
};

struct progress {
	bool playing, paused, writeback, parallel;
	uint64_t display_wait_us, interval_us;
	uint32_t intervals, max_interval_us;
	int result;
	uint32_t frames, samples, first, pages, width, height, elapsed_ms, discarded;
	uint64_t position_ms, duration_ms;
	uint64_t decode_us, display_us, stall_us;
};

/**
 * @brief Start a file on the playback worker.
 *
 * @param name Absolute path copied before returning.
 * @param ms Initial position in milliseconds.
 *
 * @retval 0 Request accepted.
 * @retval -EBUSY Playback is active.
 * @retval -EINVAL Invalid path or position.
 */
int player_start(const char *name, int32_t ms);

/**
 * @brief Send a playback command.
 *
 * @param op Pause, resume, seek or stop.
 * @param ms Seek position in milliseconds, ignored for other commands.
 *
 * @retval 0 Command accepted.
 * @retval -EALREADY Playback is idle or stopping.
 * @retval -ERANGE Invalid seek position.
 * @retval -EINVAL Unknown command.
 */
int player_control(enum command op, int32_t ms);

/**
 * @brief Snapshot the most recent playback job.
 *
 * @return Coherent status and performance totals.
 */
struct progress player_status(void);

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

struct display_result {
	int error;
	uint32_t edge;
	uint32_t elapsed_us;
};

/**
 * @brief Start one presentation while retaining the decoder lease.
 *
 * @param pic Picture valid through completion and any subsequent scanout.
 * @param parallel Allow a separate worker to present during the next decode.
 *
 * @retval 0 Submission accepted. Collect the result before the next submission.
 * @retval -EBUSY Previous submission has not been collected.
 */
int present_submit(const struct picture *pic, bool parallel);

/**
 * @brief Wait until the display worker has finished accessing the picture.
 *
 * @param[out] result Display result and timing or NULL to discard during teardown.
 *
 * @retval 0 Completion collected. Check the display error before releasing frames.
 * @retval -ENODATA No outstanding presentation.
 * @retval -ETIMEDOUT Keep all leases and retry the fence before closing the stream.
 */
int present_collect(struct display_result *result);

#endif /* VIDEO_PLAYER_H_ */
