/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared MJPEG playback types.
 */

#ifndef MJPEG_TYPES_H_
#define MJPEG_TYPES_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>

#define MJPEG_DEFAULT_FPS 15U
#define MJPEG_PATH_MAX 160U
#define MJPEG_FRAME_BUF_SIZE (256U * 1024U)

enum mjpeg_source {
	MJ_SRC_EMBEDDED = 0,
	MJ_SRC_FILE,
};

enum mjpeg_state {
	MJ_IDLE = 0,
	MJ_RUNNING = 1,
	MJ_STOPPING = 2,
};

enum mjpeg_stop_result {
	MJ_STOP_IDLE,
	MJ_STOP_STOPPING,
	MJ_STOP_REQUESTED,
};

struct mjpeg_job {
	enum mjpeg_source source;
	uint8_t stream_index;
	uint8_t layer;
	uint16_t fps;
	uint32_t loops;
	char path[MJPEG_PATH_MAX];
};

/* Consistent snapshot of cumulative timing and byte counters. */
struct mjpeg_timing_snapshot {
	uint64_t total_decode_us;
	uint64_t total_read_us;
	uint64_t total_read_bytes;
	uint64_t total_present_us;
	uint64_t total_scan_us;
	uint64_t total_decode_call_us;
	uint32_t frames_decoded;
	uint32_t frames_presented;
	uint32_t read_count;
	uint32_t scan_count;
	uint32_t decode_call_count;
};

struct mjpeg_stats {
	struct k_spinlock totals_lock;
	uint32_t frames_decoded;
	uint32_t frames_presented;
	atomic_t decode_errors;
	atomic_t malformed_frames;
	atomic_t truncated_frames;
	atomic_t oversize_frames;
	atomic_t resyncs;
	atomic_t skipped_bytes;
	atomic_t display_errors;
	atomic_t io_errors;
	atomic_t loops_done;
	atomic_t last_error;
	atomic_t last_decode_us;
	uint64_t total_decode_us;
	uint64_t total_read_us;
	uint32_t read_count;
	uint64_t total_read_bytes;
	uint64_t total_present_us;
	uint64_t total_scan_us;
	uint32_t scan_count;
	uint64_t total_decode_call_us;
	uint32_t decode_call_count;
	atomic_t last_width;
	atomic_t last_height;
	atomic_t last_stride;
	atomic_t last_luma;
	atomic_t last_chroma;
	atomic_t last_subsampling;
	atomic_t last_output;
	atomic_t started_ms;
	atomic_t ended_ms;
};

/** @brief Reset all cumulative timing counters consistently. */
static inline void mjpeg_stats_reset_timing(struct mjpeg_stats *stats)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	stats->frames_decoded = 0U;
	stats->frames_presented = 0U;
	stats->read_count = 0U;
	stats->scan_count = 0U;
	stats->decode_call_count = 0U;
	stats->total_decode_us = 0U;
	stats->total_read_us = 0U;
	stats->total_read_bytes = 0U;
	stats->total_present_us = 0U;
	stats->total_scan_us = 0U;
	stats->total_decode_call_us = 0U;
	k_spin_unlock(&stats->totals_lock, key);
}

/** @brief Record one decode attempt (successful or failed). */
static inline void mjpeg_stats_add_decode_call(struct mjpeg_stats *stats,
					       uint32_t us)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	stats->total_decode_call_us += us;
	stats->decode_call_count++;
	k_spin_unlock(&stats->totals_lock, key);
}

/** @brief Record one successful frame decode. */
static inline void mjpeg_stats_add_decode_ok(struct mjpeg_stats *stats,
					     uint32_t us)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	stats->frames_decoded++;
	stats->total_decode_us += us;
	k_spin_unlock(&stats->totals_lock, key);
}

/** @brief Record one successful frame presentation. */
static inline void mjpeg_stats_add_present_ok(struct mjpeg_stats *stats,
					      uint32_t us)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	stats->frames_presented++;
	stats->total_present_us += us;
	k_spin_unlock(&stats->totals_lock, key);
}

/** @brief Record one file read transfer and optional timed sample. */
static inline void mjpeg_stats_add_read(struct mjpeg_stats *stats,
					uint64_t bytes, uint32_t us,
					bool timed)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	if (timed) {
		stats->read_count++;
		stats->total_read_us += us;
	}
	if (bytes > 0U) {
		stats->total_read_bytes += bytes;
	}
	k_spin_unlock(&stats->totals_lock, key);
}

/** @brief Record one stream scan call. */
static inline void mjpeg_stats_add_scan(struct mjpeg_stats *stats,
					uint32_t us)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	stats->scan_count++;
	stats->total_scan_us += us;
	k_spin_unlock(&stats->totals_lock, key);
}

/** @brief Copy a consistent snapshot of all cumulative timing counters. */
static inline void mjpeg_stats_snapshot(struct mjpeg_stats *stats,
					struct mjpeg_timing_snapshot *out)
{
	k_spinlock_key_t key = k_spin_lock(&stats->totals_lock);

	out->total_decode_us = stats->total_decode_us;
	out->total_read_us = stats->total_read_us;
	out->total_read_bytes = stats->total_read_bytes;
	out->total_present_us = stats->total_present_us;
	out->total_scan_us = stats->total_scan_us;
	out->total_decode_call_us = stats->total_decode_call_us;
	out->frames_decoded = stats->frames_decoded;
	out->frames_presented = stats->frames_presented;
	out->read_count = stats->read_count;
	out->scan_count = stats->scan_count;
	out->decode_call_count = stats->decode_call_count;
	k_spin_unlock(&stats->totals_lock, key);
}

#endif /* MJPEG_TYPES_H_ */
