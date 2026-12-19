/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Asynchronous MJPEG player for the suniv video application.
 *
 * The worker thread streams frames from an embedded test stream or a FAT
 * file, decodes them with the VE and presents them through the DE1.0 frontend
 * using two application-owned output buffers.  The shell commands only start
 * or stop the worker and read atomically updated statistics, so decoding and
 * display waits never block the shell.
 *
 * Display ownership: suniv_display_present_scaled() blocks until the new
 * frame's registers are loaded at VSYNC.  The worker decodes into the buffer
 * that is not currently being scanned and alternates buffers on every
 * successful present; after present_scaled() returns the previous buffer is
 * free for the next decode.  The frontend is never stopped between frames,
 * avoiding the black flash of scaled_stop()+start per frame.
 */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/drivers/video/suniv_ve.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "jpeg_images.h"
#include "mjpeg_player.h"
#include "mjpeg_prefetch.h"
#include "mjpeg_reader.h"
#include "video_common.h"

/* Cover the larger of the configured panel and the largest built-in
 * single-frame image so all built-in assets decode on smaller panels too. */
#define OUT_MAX_WIDTH MAX(VIDEO_PANEL_WIDTH, JPEG_TEST_MAX_WIDTH)
#define OUT_MAX_HEIGHT MAX(VIDEO_PANEL_HEIGHT, JPEG_TEST_MAX_HEIGHT)
#define OUT_STRIDE ROUND_UP(OUT_MAX_WIDTH, 32U)
#define OUT_H32 ROUND_UP(OUT_MAX_HEIGHT, 32U)
#define OUT_BUF_SIZE (OUT_STRIDE * OUT_H32 * 2U)

#define MJPEG_WORKER_STACK_SIZE 4096U
#define MJPEG_WORKER_PRIORITY 7

/* The VE JPEG output uses MB32 tiles; the destination must be at least
 * one 32x32 tile (1024 bytes) aligned, otherwise tiled output is shifted. */
static uint8_t mjpeg_out[2][OUT_BUF_SIZE] __aligned(1024);
static uint8_t mjpeg_frame_buf[MJPEG_FRAME_BUF_SIZE] __aligned(32);

static K_THREAD_STACK_DEFINE(mjpeg_worker_stack, MJPEG_WORKER_STACK_SIZE);
static struct k_thread mjpeg_worker_thread;
static K_SEM_DEFINE(mjpeg_job_sem, 0, 1);
static K_SEM_DEFINE(mjpeg_stop_sem, 0, 1);
static K_MUTEX_DEFINE(mjpeg_job_lock);
static struct mjpeg_job mjpeg_active_job;
static struct mjpeg_stats stats;

static atomic_t run_state = ATOMIC_INIT(MJ_IDLE);
static atomic_t stop_request = ATOMIC_INIT(0);
/* JPEG and MJPEG share the same two buffers, including across jobs. */
static atomic_t displayed_idx = ATOMIC_INIT(-1);
static atomic_t worker_ready = ATOMIC_INIT(0);

static void mjpeg_stats_reset(void)
{
	mjpeg_stats_reset_timing(&stats);
	atomic_set(&stats.decode_errors, 0);
	atomic_set(&stats.malformed_frames, 0);
	atomic_set(&stats.truncated_frames, 0);
	atomic_set(&stats.oversize_frames, 0);
	atomic_set(&stats.resyncs, 0);
	atomic_set(&stats.skipped_bytes, 0);
	atomic_set(&stats.display_errors, 0);
	atomic_set(&stats.io_errors, 0);
	atomic_set(&stats.loops_done, 0);
	atomic_set(&stats.last_error, 0);
	atomic_set(&stats.last_decode_us, 0);
	atomic_set(&stats.last_width, 0);
	atomic_set(&stats.last_height, 0);
	atomic_set(&stats.last_stride, 0);
	atomic_set(&stats.last_luma, 0);
	atomic_set(&stats.last_chroma, 0);
	atomic_set(&stats.last_subsampling, 0);
	atomic_set(&stats.last_output, 0);
	atomic_set(&stats.started_ms, 0);
	atomic_set(&stats.ended_ms, 0);
}

/* Keep the deadline in ticks multiplied by fps, retaining fractional
 * ticks across frames. Decode ahead of the deadline and wait only before
 * submitting a complete frame. Do not accumulate debt during an I/O stall.
 */
static bool mjpeg_wait_for_frame(uint16_t fps, int64_t *deadline)
{
	if (fps != 0U) {
		int64_t now = k_uptime_ticks() * fps;

		if (*deadline == 0 || now - *deadline >= CONFIG_SYS_CLOCK_TICKS_PER_SEC) {
			*deadline = now;
		}
		if (*deadline > now) {
			int64_t wake = DIV_ROUND_UP(*deadline, fps);

#if defined(CONFIG_TIMEOUT_64BIT)
			(void)k_sem_take(&mjpeg_stop_sem, K_TIMEOUT_ABS_TICKS(wake));
#else
			int64_t delta = wake - k_uptime_ticks();

			if (delta > 0) {
				(void)k_sem_take(&mjpeg_stop_sem, K_TICKS(MAX(delta - 1, 1)));
			}
#endif
		}
		*deadline += CONFIG_SYS_CLOCK_TICKS_PER_SEC;
	}
	return atomic_get(&stop_request) == 0;
}

static int back_buffer_index(void)
{
	return atomic_get(&displayed_idx) == 0 ? 1 : 0;
}

enum frame_result {
	FRAME_PRESENTED,
	FRAME_SKIPPED,
	FRAME_FATAL,
};

static enum frame_result mjpeg_play_frame(const uint8_t *src, size_t len,
				       const struct mjpeg_job *job, bool *display_ready,
				       int64_t *deadline)
{
	const struct device *ve_dev = video_ve_dev();
	const struct device *display = video_display_dev();
	struct suniv_ve_jpeg_result res;
	struct suniv_display_frame frame = { 0 };
	uint16_t dst_x;
	uint16_t dst_y;
	uint16_t dst_w;
	uint16_t dst_h;
	int idx = back_buffer_index();
	uint8_t *out = mjpeg_out[idx];
	int ret;

	{
		uint32_t t0 = k_cycle_get_32();

		ret = suniv_ve_jpeg_decode(ve_dev, src, len, out,
					   sizeof(mjpeg_out[0]), &res);
		mjpeg_stats_add_decode_call(&stats,
					    video_cycles_to_us(k_cycle_get_32() - t0));
	}
	if (ret != 0) {
		atomic_inc(&stats.decode_errors);
		atomic_set(&stats.last_error, (atomic_val_t)ret);
		/* Only skip bad/unsupported frames and bitstream errors
		 * for which the engine has already recovered. A timeout,
		 * failed reset or unavailable device terminates the job.
		 */
		switch (ret) {
		case -EINVAL:
		case -ENOTSUP:
		case -ENOSPC:
		case -EIO:
			return FRAME_SKIPPED;
		default:
			return FRAME_FATAL;
		}
	}

	mjpeg_stats_add_decode_ok(&stats, res.decode_us);
	atomic_set(&stats.last_decode_us, (atomic_val_t)res.decode_us);
	atomic_set(&stats.last_width, res.width);
	atomic_set(&stats.last_height, res.height);
	atomic_set(&stats.last_stride, res.stride);
	atomic_set(&stats.last_luma, res.luma_size);
	atomic_set(&stats.last_chroma, res.chroma_size);
	atomic_set(&stats.last_subsampling, res.subsampling);
	atomic_set(&stats.last_output, res.output);

	if (!mjpeg_wait_for_frame(job->fps, deadline)) {
		return FRAME_SKIPPED;
	}

	if (!*display_ready) {
		ret = display_blanking_off(display);
		if (ret != 0) {
			atomic_inc(&stats.display_errors);
			atomic_set(&stats.last_error, (atomic_val_t)ret);
			return FRAME_FATAL;
		}
		*display_ready = true;
	}

	frame.color_range = SUNIV_DISPLAY_RANGE_FULL;
	frame.fmt = (res.output == SUNIV_VE_JPEG_OUT_NV16_TILED) ?
			    SUNIV_DISPLAY_FMT_NV16_TILED :
			    SUNIV_DISPLAY_FMT_NV12_TILED;
	frame.data[0] = out;
	frame.data[1] = out + res.luma_size;
	frame.stride[0] = res.stride;
	frame.stride[1] = res.stride;
	frame.width = res.width;
	frame.height = res.height;

	video_fit_rect(res.width, res.height, &dst_x, &dst_y, &dst_w, &dst_h);
	{
		uint32_t t0 = k_cycle_get_32();
		uint32_t present_us;

		ret = suniv_display_present_scaled(display, job->layer, &frame,
						   dst_x, dst_y, dst_w, dst_h);
		present_us = video_cycles_to_us(k_cycle_get_32() - t0);
		if (ret != 0) {
			atomic_inc(&stats.display_errors);
			atomic_set(&stats.last_error, (atomic_val_t)ret);
			(void)suniv_display_scaled_stop(display);
			atomic_set(&displayed_idx, -1);
			return FRAME_FATAL;
		}
		mjpeg_stats_add_present_ok(&stats, present_us);
	}

	/* present_scaled() waited for the VSYNC load of this frame, so the
	 * previous buffer is no longer scanned and is free for the next
	 * decode. */
	atomic_set(&displayed_idx, idx);
	return FRAME_PRESENTED;
}

static void mjpeg_run_job(const struct mjpeg_job *job)
{
	struct mjpeg_reader reader;
	struct suniv_ve_mjpeg_scanner scanner = {0};
	bool display_ready = false;
	bool eof = false;
	bool presented = false;
	bool need_more = true;
	size_t have = 0U;
	uint32_t loops_done = 0U;
	int64_t deadline = 0;
	int ret;

	ret = mjpeg_reader_open(&reader, job, &stats);
	if (ret != 0) {
		(void)mjpeg_reader_close(&reader);
		atomic_inc(&stats.io_errors);
		atomic_set(&stats.last_error, (atomic_val_t)ret);
		return;
	}

	for (;;) {
		if (atomic_get(&stop_request) != 0) {
			break;
		}

		/* Drain complete frames already buffered before reading more.
		 * Otherwise small frames build a large memmove backlog.
		 */
		if (!eof && (need_more || have == 0U) && have < sizeof(mjpeg_frame_buf)) {
			size_t want = sizeof(mjpeg_frame_buf) - have;

			if (want > MJPEG_CHUNK_SIZE) {
				want = MJPEG_CHUNK_SIZE;
			}
			ret = mjpeg_reader_read(&reader, mjpeg_frame_buf + have,
						want);
			if (ret < 0) {
				atomic_inc(&stats.io_errors);
				atomic_set(&stats.last_error,
					   (atomic_val_t)ret);
				break;
			}
			if (ret == 0) {
				eof = true;
			} else {
				have += (size_t)ret;
			}
		}

		if (have == 0U && eof) {
			loops_done++;
			atomic_set(&stats.loops_done, (atomic_val_t)loops_done);
			/* Never spin on an empty or wholly undecodable file. */
			if (!presented) {
				(void)atomic_cas(&stats.last_error, 0, -ENODATA);
				break;
			}
			if (job->loops != 0U && loops_done >= job->loops) {
				break;
			}
			if (atomic_get(&stop_request) != 0) {
				break;
			}
			ret = mjpeg_reader_rewind(&reader);
			if (ret != 0) {
				atomic_inc(&stats.io_errors);
				atomic_set(&stats.last_error,
					   (atomic_val_t)ret);
				break;
			}
			eof = false;
			presented = false;
			continue;
		}
		if (have == 0U) {
			continue;
		}

		struct suniv_ve_mjpeg_scan_result res;
		int scan_ret;
		{
			uint32_t t0 = k_cycle_get_32();

			scan_ret = suniv_ve_mjpeg_scan_update(&scanner,
				mjpeg_frame_buf, have,
				sizeof(mjpeg_frame_buf), eof, &res);
			mjpeg_stats_add_scan(&stats,
					     video_cycles_to_us(k_cycle_get_32() - t0));
		}

		if (scan_ret != 0) {
			atomic_inc(&stats.io_errors);
			atomic_set(&stats.last_error, (atomic_val_t)scan_ret);
			break;
		}

		need_more = res.status == SUNIV_VE_MJPEG_SCAN_NEED_MORE ||
			    res.status == SUNIV_VE_MJPEG_SCAN_SKIP;
		if (res.status == SUNIV_VE_MJPEG_SCAN_FRAME) {
			enum frame_result outcome;

			if (res.offset != 0U) {
				memmove(mjpeg_frame_buf,
					mjpeg_frame_buf + res.offset,
					have - res.offset);
				have -= res.offset;
			}
			if (res.frame_len > have) {
				atomic_inc(&stats.io_errors);
				atomic_set(&stats.last_error, -EINVAL);
				break;
			}
			outcome = mjpeg_play_frame(mjpeg_frame_buf, res.frame_len,
						    job, &display_ready, &deadline);
			if (outcome == FRAME_FATAL) {
				break;
			}
			if (outcome == FRAME_PRESENTED) {
				presented = true;
			}
			{
				size_t rem = have - res.frame_len;

				if (rem > 0U) {
					memmove(mjpeg_frame_buf,
						mjpeg_frame_buf + res.frame_len,
						rem);
				}
				have = rem;
			}
			/* Yield between scan errors even during unpaced playback. */
			k_yield();
			continue;
		}

		if (res.status == SUNIV_VE_MJPEG_SCAN_NEED_MORE) {
			if (eof) {
				/* Scanner normally reports ERROR at EOF for an
				 * incomplete frame; guard against a deadlock if
				 * it ever does not. */
				atomic_inc(&stats.truncated_frames);
				atomic_inc(&stats.resyncs);
				have = 0U;
				continue;
			}
			if (res.discard > 0U && res.discard <= have) {
				memmove(mjpeg_frame_buf,
					mjpeg_frame_buf + res.discard,
					have - res.discard);
				have -= res.discard;
			} else if (have == sizeof(mjpeg_frame_buf)) {
				/* No room to grow; drop one byte to make
				 * progress and let the scanner resync. */
				atomic_inc(&stats.oversize_frames);
				atomic_inc(&stats.resyncs);
				atomic_add(&stats.skipped_bytes, 1);
				memmove(mjpeg_frame_buf,
					mjpeg_frame_buf + 1U, have - 1U);
				have--;
				scanner = (struct suniv_ve_mjpeg_scanner){0};
			}
			k_yield();
			continue;
		}

		if (res.status == SUNIV_VE_MJPEG_SCAN_SKIP) {
			uint32_t drop = res.discard;

			if (drop > have) {
				drop = (uint32_t)have;
			}
			if (drop > 0U) {
				atomic_add(&stats.skipped_bytes,
					   (atomic_val_t)drop);
				memmove(mjpeg_frame_buf,
					mjpeg_frame_buf + drop, have - drop);
				have -= drop;
			}
			/* drop == 0 keeps a trailing 0xFF for the next read
			 * (a marker split across chunks). */
			k_yield();
			continue;
		}

		if (res.status == SUNIV_VE_MJPEG_SCAN_ERROR) {
			uint32_t drop = res.discard;

			if (res.error == SUNIV_VE_MJPEG_ERR_TRUNCATED) {
				atomic_inc(&stats.truncated_frames);
			} else if (res.error ==
				   SUNIV_VE_MJPEG_ERR_MALFORMED) {
				atomic_inc(&stats.malformed_frames);
			} else if (res.error ==
				   SUNIV_VE_MJPEG_ERR_TOO_LARGE) {
				atomic_inc(&stats.oversize_frames);
			}
			atomic_inc(&stats.resyncs);
			if (drop > have) {
				drop = (uint32_t)have;
			}
			if (drop == 0U && have > 0U) {
				drop = 1U;
			}
			atomic_add(&stats.skipped_bytes,
				   (atomic_val_t)drop);
			if (drop > 0U) {
				memmove(mjpeg_frame_buf,
					mjpeg_frame_buf + drop, have - drop);
				have -= drop;
			}
			k_yield();
			continue;
		}

		/* Unknown status: stop to avoid an infinite loop. */
		atomic_inc(&stats.io_errors);
		atomic_set(&stats.last_error, -EINVAL);
		break;
	}

	ret = mjpeg_reader_close(&reader);
	if (ret != 0) {
		atomic_inc(&stats.io_errors);
		atomic_set(&stats.last_error, (atomic_val_t)ret);
	}
}

static void mjpeg_worker(void *arg1, void *arg2, void *arg3)
{
	ARG_UNUSED(arg1);
	ARG_UNUSED(arg2);
	ARG_UNUSED(arg3);

	for (;;) {
		struct mjpeg_job job;

		k_sem_take(&mjpeg_job_sem, K_FOREVER);
		k_mutex_lock(&mjpeg_job_lock, K_FOREVER);
		job = mjpeg_active_job;
		k_mutex_unlock(&mjpeg_job_lock);

		mjpeg_run_job(&job);
		atomic_set(&stats.ended_ms, (atomic_val_t)k_uptime_get_32());
		atomic_set(&run_state, MJ_IDLE);
		video_output_release();
	}
}

int mjpeg_player_init(void)
{
	if (atomic_cas(&worker_ready, 0, 1) == false) {
		return -EALREADY;
	}
	k_thread_create(&mjpeg_worker_thread, mjpeg_worker_stack,
			K_THREAD_STACK_SIZEOF(mjpeg_worker_stack), mjpeg_worker,
			NULL, NULL, NULL, K_PRIO_PREEMPT(MJPEG_WORKER_PRIORITY),
			0, K_NO_WAIT);
	return 0;
}

int mjpeg_player_start(const struct mjpeg_job *job)
{
	k_mutex_lock(&mjpeg_job_lock, K_FOREVER);
	if (atomic_get(&run_state) != MJ_IDLE || !video_output_claim()) {
		k_mutex_unlock(&mjpeg_job_lock);
		return -EBUSY;
	}
	mjpeg_active_job = *job;
	mjpeg_stats_reset();
	k_sem_reset(&mjpeg_stop_sem);
	atomic_set(&stop_request, 0);
	atomic_set(&stats.started_ms, (atomic_val_t)k_uptime_get_32());
	atomic_set(&stats.ended_ms, 0);
	atomic_set(&run_state, MJ_RUNNING);
	k_mutex_unlock(&mjpeg_job_lock);
	k_sem_give(&mjpeg_job_sem);
	return 0;
}

uint8_t *mjpeg_player_acquire_output(size_t *capacity)
{
	/* Serialize the entire still operation against job submission. The
	 * worker publishes MJ_IDLE only after its final display update. */
	k_mutex_lock(&mjpeg_job_lock, K_FOREVER);
	if (atomic_get(&run_state) != MJ_IDLE || !video_output_claim()) {
		k_mutex_unlock(&mjpeg_job_lock);
		return NULL;
	}

	*capacity = sizeof(mjpeg_out[0]);
	return mjpeg_out[back_buffer_index()];
}

void mjpeg_player_release_output(bool presented)
{
	if (presented) {
		atomic_set(&displayed_idx, back_buffer_index());
	}
	video_output_release();
	k_mutex_unlock(&mjpeg_job_lock);
}

enum mjpeg_state mjpeg_player_state(void)
{
	return (enum mjpeg_state)atomic_get(&run_state);
}

enum mjpeg_stop_result mjpeg_player_request_stop(void)
{
	for (;;) {
		enum mjpeg_state state = mjpeg_player_state();

		if (state == MJ_IDLE) {
			return MJ_STOP_IDLE;
		}
		if (state == MJ_STOPPING) {
			return MJ_STOP_STOPPING;
		}
		if (atomic_cas(&run_state, MJ_RUNNING, MJ_STOPPING)) {
			atomic_set(&stop_request, 1);
			k_sem_give(&mjpeg_stop_sem);
			return MJ_STOP_REQUESTED;
		}
	}
}

struct mjpeg_job mjpeg_player_job(void)
{
	struct mjpeg_job job;

	k_mutex_lock(&mjpeg_job_lock, K_FOREVER);
	job = mjpeg_active_job;
	k_mutex_unlock(&mjpeg_job_lock);
	return job;
}

struct mjpeg_stats *mjpeg_player_stats(void)
{
	return &stats;
}
