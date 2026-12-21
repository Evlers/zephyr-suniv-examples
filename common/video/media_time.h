/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MP4 edit-list mapping from raw track timestamps to movie presentation time.
 */

#ifndef VIDEO_MEDIA_TIME_H_
#define VIDEO_MEDIA_TIME_H_

#include <stdint.h>

#include <zephyr/media/mp4.h>

static inline int64_t media_ticks_to_us(uint64_t ticks, uint32_t timescale)
{
	if (timescale == 0U) {
		return 0;
	}
	return (int64_t)((ticks / timescale) * 1000000ULL +
			 ((ticks % timescale) * 1000000ULL) / timescale);
}

static inline int64_t media_signed_ticks_to_us(int64_t ticks, uint32_t timescale)
{
	if (timescale == 0U) {
		return 0;
	}
	uint64_t magnitude = ticks < 0 ? (uint64_t)(-(ticks + 1)) + 1U : (uint64_t)ticks;
	int64_t us = media_ticks_to_us(magnitude, timescale);

	return ticks < 0 ? -us : us;
}

static inline int64_t media_signed_us_to_ticks(int64_t us, uint32_t timescale)
{
	if (timescale == 0U) {
		return 0;
	}
	uint64_t magnitude = us < 0 ? (uint64_t)(-(us + 1)) + 1U : (uint64_t)us;
	uint64_t ticks = (magnitude / 1000000ULL) * timescale +
			 ((magnitude % 1000000ULL) * timescale) / 1000000ULL;

	return us < 0 ? -(int64_t)ticks : (int64_t)ticks;
}

static inline int64_t track_edit_start_us(const struct mp4_track *track)
{
	if (track == NULL || track->movie_timescale == 0U) {
		return 0;
	}
	return media_ticks_to_us(track->edit_start, track->movie_timescale);
}

static inline int64_t track_edit_end_us(const struct mp4_track *track)
{
	if (track == NULL || track->timescale == 0U) {
		return 0;
	}
	int64_t start = track_edit_start_us(track);

	if (track->edit_duration != 0U && track->movie_timescale != 0U) {
		return start + media_ticks_to_us(track->edit_duration, track->movie_timescale);
	}
	return start + media_ticks_to_us(track->duration, track->timescale);
}

static inline int64_t track_pts_us(const struct mp4_track *track, int64_t raw_pts)
{
	if (track == NULL || track->timescale == 0U) {
		return 0;
	}
	return track_edit_start_us(track) +
	       media_signed_ticks_to_us(raw_pts - track->edit_media_time, track->timescale);
}

#endif /* VIDEO_MEDIA_TIME_H_ */
