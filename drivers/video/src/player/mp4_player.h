/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Asynchronous MP4 playback and presentation clock.
 */

#ifndef VIDEO_MP4_PLAYER_H_
#define VIDEO_MP4_PLAYER_H_

#include <stdbool.h>
#include <stdint.h>

#define MP4_OUTPUT_BUFFERS 2U

enum mp4_request {
	MP4_STOP,
	MP4_PAUSE,
	MP4_RESUME,
	MP4_SEEK,
};

enum mp4_mode {
	MP4_PLAY,
	MP4_BENCH,
	MP4_WB,
	MP4_CHECK,
};

struct mp4_cost {
	uint64_t total_us;
	uint32_t count, max_us;
};

struct playback_stats {
	struct mp4_cost index, read, stall, decode, wb, pace, output, interval;
	enum mp4_mode mode;
	uint32_t frames, samples, first, crc, discarded;
	uint32_t refresh_gaps[3];
	uint32_t pages, open_pages, open_ms, seek_ms, elapsed_ms;
	unsigned int tracks;
	int result;
	bool running, paused, writeback;
};

/**
 * @brief Start a file playback or write-back job.
 *
 * @param[in] filename Absolute file path copied before returning.
 * @param[in] mode Timed playback, unpaced display, or write-back verification.
 * @param[in] target Start position in milliseconds.
 *
 * @retval 0 Queued for asynchronous playback.
 * @retval -EBUSY Another player owns the output.
 * @retval -EINVAL Invalid path or start position.
 */
int mp4_player_start(const char *filename, enum mp4_mode mode, int32_t target);

/**
 * @brief Request a change to the running job.
 *
 * @param[in] request Playback control operation.
 * @param[in] target Position in milliseconds for MP4_SEEK, ignored otherwise.
 *
 * @return Zero or a negative errno.
 */
int mp4_player_request(enum mp4_request request, int32_t target);

/**
 * @brief Read a coherent snapshot of the active or most recent job.
 *
 * @return Playback state, timings and counters.
 */
struct playback_stats mp4_player_status(void);
#endif
