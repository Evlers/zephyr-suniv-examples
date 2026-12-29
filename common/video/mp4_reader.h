/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bounded asynchronous MP4 access unit reader.
 */

#ifndef VIDEO_MP4_READER_H_
#define VIDEO_MP4_READER_H_

#include <zephyr/kernel.h>
#include <zephyr/fs/fs.h>
#include <zephyr/media/container/mp4.h>

#define MP4_SAMPLE_BYTES (CONFIG_VIDEO_MP4_SAMPLE_KIB * 1024U)

struct mp4_packet {
	struct mp4_sample sample;
	uint32_t index_us, read_us, pages;
	/* Exclusive, 32-byte aligned MP4_SAMPLE_BYTES slot until release.
	 * A consumer may normalize the length prefixes in place.
	 */
	uint8_t *data;
};

/**
 * @brief Open a demux session on a stationary, caller-owned file.
 *
 * @param[out] work Demux workspace retained until the reader stops.
 * @param[in] file Open file owned by the player.
 * @param[in] size File size in bytes.
 * @param[in] cancel Optional playback cancellation flag polled during I/O.
 *
 * @return Track count or a negative parser or file error.
 */
int mp4_reader_open(union mp4_workspace *work, struct fs_file_t *file, uint64_t size,
		    atomic_t *cancel);

/**
 * @brief Transfer exclusive index and file access to the reader thread.
 *
 * @param[in] track Selected video track.
 * @param[in] first First sample to read.
 * @param[in] end Exclusive sample limit.
 */
void mp4_reader_start(unsigned int track, uint32_t first, uint32_t end);

/**
 * @brief Wait for the next access unit in decode order.
 *
 * The wait observes the cancellation flag supplied to mp4_reader_open().
 *
 * @param[out] packet Borrowed packet valid until release.
 *
 * @retval 0 Packet available. Release it once after decoding.
 * @retval -ECANCELED The playback cancellation flag was set while waiting.
 * @return Negative errno on failure. Stop the reader before another call.
 */
int mp4_reader_next(const struct mp4_packet **packet);

/**
 * @brief Return the current packet after the decoder stops reading it.
 */
void mp4_reader_release(void);

/**
 * @brief Join the producer before seeking, closing or reusing the workspace.
 */
void mp4_reader_stop(void);

#endif
