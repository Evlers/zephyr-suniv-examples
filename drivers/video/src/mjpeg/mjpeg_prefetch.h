/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bounded file read-ahead for the single MJPEG playback worker.
 */

#ifndef MJPEG_PREFETCH_H_
#define MJPEG_PREFETCH_H_

#define MJPEG_CHUNK_SIZE 16384U

#if defined(CONFIG_FILE_SYSTEM)
#include <zephyr/fs/fs.h>

/**
 * @brief Start reading ahead from the current file position.
 *
 * Only the playback worker may start, consume and stop a prefetch session.
 * Stop the session before seeking, closing the file or starting another one.
 *
 * @param file Open file owned by the producer until mjpeg_prefetch_stop() returns.
 */
void mjpeg_prefetch_start(struct fs_file_t *file);

/**
 * @brief Copy bytes from the next available part of the prefetched stream.
 *
 * A zero or negative result ends the stream. Stop the session before reuse.
 *
 * @param[out] dst Destination buffer.
 * @param capacity Available space in bytes, greater than zero.
 * @param[out] read_us Read time in microseconds, or UINT32_MAX for a continued chunk.
 *
 * @retval 0 End of file.
 * @return Number of bytes copied, or a negative file read error.
 */
int mjpeg_prefetch_read(uint8_t *dst, size_t capacity, uint32_t *read_us);

/**
 * @brief Stop prefetching and wait for any active file read to complete.
 */
void mjpeg_prefetch_stop(void);

#endif /* CONFIG_FILE_SYSTEM */
#endif /* MJPEG_PREFETCH_H_ */
