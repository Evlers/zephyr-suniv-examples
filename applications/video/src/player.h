/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shell-facing video player control and status interface.
 */

#ifndef VIDEO_PLAYER_H_
#define VIDEO_PLAYER_H_

#include <stdbool.h>
#include <stdint.h>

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
	uint32_t audio_rate, audio_channels, audio_frames, audio_blocks, audio_underruns;
	uint64_t audio_decode_us, av_sync_abs_us;
	uint32_t av_sync_frames, av_sync_max_us;
	uint32_t late_dropped, clipped, video_ahead_us, video_behind_us;
	int64_t av_sync_signed_us;
	int audio_error;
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

#endif /* VIDEO_PLAYER_H_ */
