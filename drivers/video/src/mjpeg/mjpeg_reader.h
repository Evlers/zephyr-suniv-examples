/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MJPEG stream and file reader for the video application.
 */

#ifndef MJPEG_READER_H_
#define MJPEG_READER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(CONFIG_FILE_SYSTEM)
#include "video_file.h"
#endif

#include "mjpeg_types.h"

struct mjpeg_reader {
	enum mjpeg_source source;
	const uint8_t *mem;
	size_t mem_size;
	size_t mem_pos;
	struct mjpeg_stats *stats;
#if defined(CONFIG_FILE_SYSTEM)
	struct video_file input;
#endif
};

/**
 * @brief Open an embedded stream or a file source and start read-ahead.
 *
 * For file paths the required FAT volume is acquired from the persistent
 * media manager and pinned until mjpeg_reader_close(). The volume stays
 * mounted after the file is closed.
 *
 * @param reader Reader state to initialize.
 * @param job Job describing the embedded stream or path to open.
 * @param stats Statistics structure updated by reads.
 *
 * @retval 0 Source opened.
 * @retval -EINVAL Invalid embedded stream index.
 * @retval -ENOTSUP File system support not built in.
 * @retval -ENODEV No media or a different medium is present.
 * @return Other negative errors from volume or file operations.
 */
int mjpeg_reader_open(struct mjpeg_reader *reader,
		      const struct mjpeg_job *job,
		      struct mjpeg_stats *stats);

/**
 * @brief Read stream or file bytes.
 *
 * @param reader Open reader.
 * @param[out] dst Destination buffer.
 * @param max_len Destination capacity in bytes.
 *
 * @return Bytes read (0 at EOF), or a negative error code.
 */
int mjpeg_reader_read(struct mjpeg_reader *reader, uint8_t *dst,
		      size_t max_len);

/**
 * @brief Rewind an embedded stream or file to the beginning.
 *
 * Stops read-ahead before seeking and restarts it after a successful seek.
 *
 * @param reader Open reader.
 *
 * @retval 0 Rewound.
 * @retval -EBADF File source is not open.
 * @retval -ENOTSUP File system support not built in.
 * @return Negative error from fs_seek().
 */
int mjpeg_reader_rewind(struct mjpeg_reader *reader);

/**
 * @brief Stop read-ahead, close the file and release the volume reference.
 *
 * Read-ahead is stopped and the file closed before the volume reference is
 * released. The volume itself stays mounted.
 *
 * @param reader Reader to close.
 *
 * @retval 0 Closed successfully or nothing to close.
 * @return Negative error from file close.
 */
int mjpeg_reader_close(struct mjpeg_reader *reader);

#endif /* MJPEG_READER_H_ */
