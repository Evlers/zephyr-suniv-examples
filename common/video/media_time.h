/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MP4 edit-list mapping from raw track timestamps to movie presentation time.
 */

#ifndef VIDEO_MEDIA_TIME_H_
#define VIDEO_MEDIA_TIME_H_

#include <errno.h>
#include <stdint.h>

#include <zephyr/media/mp4.h>

/**
 * @brief Check track timing before converting timestamps.
 *
 * @param t Track with media and movie timescales.
 *
 * @retval 0 The track timing is within the supported range.
 * @retval -EINVAL The track is NULL, a timescale is zero or the media start is negative.
 * @retval -EOVERFLOW The duration or edit exceeds the supported range.
 */
static inline int media_validate_time(const struct mp4_track *t)
{
	if (!t || !t->timescale || !t->movie_timescale || t->edit_media_time < 0) {
		return -EINVAL;
	}
	uint64_t limit = (uint64_t)INT32_MAX * t->movie_timescale / 1000U;

	if (t->duration > (uint64_t)INT32_MAX * t->timescale / 1000U ||
	    (uint64_t)t->edit_media_time > t->duration ||
	    t->edit_start > limit || t->edit_duration > limit - t->edit_start) {
		return -EOVERFLOW;
	}
	return 0;
}

/**
 * @brief Round an absolute timestamp to the nearest destination tick.
 *
 * Convert absolute boundaries to avoid accumulating per-frame rounding errors.
 *
 * @param value Signed timestamp in source ticks, including negative priming offsets.
 * @param from Nonzero source frequency in ticks per second.
 * @param to Destination frequency in ticks per second.
 *
 * @return Signed destination ticks with ties rounded away from zero.
 */
static inline int64_t media_rescale(int64_t value, uint32_t from, uint32_t to)
{
	int64_t whole = value / from;
	int64_t part = (value % from) * to;
	int64_t half = from / 2U;

	return whole * to + (part + (part < 0 ? -half : half)) / from;
}

/**
 * @brief Convert an unsigned track timestamp to microseconds.
 *
 * @param ticks Unsigned track timestamp in ticks.
 * @param timescale Track ticks per second.
 *
 * @return Microseconds truncated toward zero, or zero for a zero timescale.
 */
static inline int64_t media_ticks_to_us(uint64_t ticks, uint32_t timescale)
{
	if (timescale == 0U) {
		return 0;
	}
	return (int64_t)((ticks / timescale) * 1000000ULL +
			 ((ticks % timescale) * 1000000ULL) / timescale);
}

/**
 * @brief Convert a signed track timestamp to microseconds.
 *
 * @param ticks Signed track timestamp in ticks.
 * @param timescale Track ticks per second.
 *
 * @return Signed microseconds truncated toward zero, or zero for a zero timescale.
 */
static inline int64_t media_signed_ticks_to_us(int64_t ticks, uint32_t timescale)
{
	if (timescale == 0U) {
		return 0;
	}
	uint64_t magnitude = ticks < 0 ? (uint64_t)(-(ticks + 1)) + 1U : (uint64_t)ticks;
	int64_t us = media_ticks_to_us(magnitude, timescale);

	return ticks < 0 ? -us : us;
}

/**
 * @brief Convert a signed time offset to track ticks.
 *
 * @param us Signed time offset in microseconds.
 * @param timescale Track ticks per second.
 *
 * @return Signed track ticks truncated toward zero, or zero for a zero timescale.
 */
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

/**
 * @brief Locate the start of the media edit on the movie timeline.
 *
 * @param track MP4 track, or NULL if unavailable.
 *
 * @return Leading delay in microseconds, or zero without valid movie timing.
 */
static inline int64_t track_edit_start_us(const struct mp4_track *track)
{
	if (track == NULL || track->movie_timescale == 0U) {
		return 0;
	}
	return media_ticks_to_us(track->edit_start, track->movie_timescale);
}

/**
 * @brief Locate the exclusive end of the edit on the movie timeline.
 *
 * Use the track duration when the movie has no explicit edit duration.
 *
 * @param track MP4 track, or NULL if unavailable.
 *
 * @return End time in microseconds, or zero for a missing track or zero media timescale.
 */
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

/**
 * @brief Map a raw presentation timestamp onto the movie timeline.
 *
 * @param track MP4 track, or NULL if unavailable.
 * @param raw_pts Presentation timestamp in track ticks before applying edits.
 *
 * @return Signed movie time in microseconds, or zero without a valid track timescale.
 */
static inline int64_t track_pts_us(const struct mp4_track *track, int64_t raw_pts)
{
	if (track == NULL || track->timescale == 0U) {
		return 0;
	}
	return track_edit_start_us(track) +
	       media_signed_ticks_to_us(raw_pts - track->edit_media_time, track->timescale);
}

#endif /* VIDEO_MEDIA_TIME_H_ */
