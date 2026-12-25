/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_WAV_H_
#define AUDIO_WAV_H_

#include <zephyr/fs/fs.h>
#include <zephyr/media/wav.h>

/**
 * @brief Parse a WAV file and position it at the first audio frame.
 *
 * @param[in,out] file Open file.
 * @param[out] info Stream metadata.
 *
 * @retval 0 Ready for playback.
 * @return Negative parser or filesystem error.
 */
int wav_file_start(struct fs_file_t *file, struct wav_info *info);

/**
 * @brief Read an exact byte count from a WAV header or payload.
 *
 * @param[in,out] file Open file advanced by the bytes read.
 * @param[out] buf Destination with space for len bytes.
 * @param len Required byte count.
 *
 * @retval 0 All bytes were read.
 * @retval -EIO The file ended early.
 * @return Other negative filesystem error.
 */
int wav_read_exact(struct fs_file_t *file, void *buf, size_t len);

#endif /* AUDIO_WAV_H_ */
