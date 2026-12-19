/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Asynchronous MJPEG playback API for the suniv video application.
 */

#ifndef MJPEG_PLAYER_H_
#define MJPEG_PLAYER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mjpeg_types.h"

/**
 * @brief Create the playback worker thread.
 *
 * Must be called once before any MJPEG shell command is used.
 *
 * @retval 0 Success.
 * @retval -EALREADY Already initialized.
 */
int mjpeg_player_init(void);

/**
 * @brief Queue a new MJPEG playback job.
 *
 * The player must be idle. Job statistics are reset and the worker starts
 * immediately.
 *
 * @param job Job description to copy and queue.
 *
 * @retval 0 Job queued.
 * @retval -EBUSY Playback is already active.
 */
int mjpeg_player_start(const struct mjpeg_job *job);

/**
 * @brief Reserve the inactive VE output buffer for a still image or write-back.
 *
 * On success, call mjpeg_player_release_output() from the same thread even
 * if decoding or presentation fails.
 *
 * @param[out] capacity Available buffer size in bytes on success.
 *
 * @return Reserved buffer, or NULL while a playback job is pending or active.
 */
uint8_t *mjpeg_player_acquire_output(size_t *capacity);

/**
 * @brief Release the buffer reserved by mjpeg_player_acquire_output().
 *
 * @param presented True after a successful display load, false for write-back or failure.
 */
void mjpeg_player_release_output(bool presented);

/**
 * @brief Return the current player state.
 *
 * @return Current player state.
 */
enum mjpeg_state mjpeg_player_state(void);

/**
 * @brief Request an active playback job to stop.
 *
 * @return Result of the stop request.
 */
enum mjpeg_stop_result mjpeg_player_request_stop(void);

/**
 * @brief Return a snapshot of the active or most recent job.
 *
 * @return Copy of the job description.
 */
struct mjpeg_job mjpeg_player_job(void);

/**
 * @brief Return the playback statistics storage.
 *
 * @return Pointer to the shared statistics structure. Use
 *         mjpeg_stats_snapshot() for a consistent timing snapshot.
 */
struct mjpeg_stats *mjpeg_player_stats(void);

#endif /* MJPEG_PLAYER_H_ */
