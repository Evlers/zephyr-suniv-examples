/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * PCM placement on the movie timeline, in samples per channel.
 */
#ifndef VIDEO_PLAYER_PCM_TIMELINE_H_
#define VIDEO_PLAYER_PCM_TIMELINE_H_

#include "media_time.h"

struct pcm_slice {
	uint64_t gap;
	uint32_t skip;
	uint32_t frames;
};

/**
 * @brief Clip a decoded AAC frame to the requested playback interval.
 *
 * Allow one track tick of rounding error when the track clock is coarser than PCM.
 *
 * @param pos First decoded sample position on the movie timeline.
 * @param decoded Number of decoded PCM frames per channel.
 * @param duration Packet duration in track ticks, or zero to use the decoded length.
 * @param scale Nonzero track timescale in ticks per second.
 * @param rate PCM sample rate in Hz.
 * @param cursor Next sample position to emit.
 * @param edit First sample position included in the edit.
 * @param end Exclusive end of the edit in samples.
 *
 * @return Leading silence, skipped samples and retained frames per channel.
 */
static inline struct pcm_slice pcm_slice_at(int64_t pos, uint32_t decoded, uint32_t duration,
					    uint32_t scale, uint32_t rate, int64_t cursor,
					    int64_t edit, int64_t end)
{
	struct pcm_slice slice = {0};
	int64_t tolerance = scale < rate ? (rate + scale - 1U) / scale : 0;
	int64_t count = duration ? media_rescale(duration, scale, rate) : decoded;

	if (pos < end && cursor >= edit && pos >= edit && pos >= cursor - tolerance &&
	    pos <= cursor + tolerance) {
		pos = cursor;
	}
	if (count + tolerance >= decoded) {
		count = decoded;
	}
	int64_t first = cursor > edit ? cursor : edit;
	int64_t last = pos + count;

	if (first < pos) {
		first = pos;
	}
	if (last > end) {
		last = end;
	}
	if (last > first) {
		slice.gap = first - cursor;
		slice.skip = first - pos;
		slice.frames = last - first;
	}
	return slice;
}

#endif /* VIDEO_PLAYER_PCM_TIMELINE_H_ */
