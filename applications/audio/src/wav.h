/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal RIFF/WAVE PCM16 header parser for the audio example.
 */

#ifndef AUDIO_WAV_H_
#define AUDIO_WAV_H_

#include <stddef.h>
#include <stdint.h>

#include <zephyr/fs/fs.h>

struct wav_info {
	uint16_t channels;
	uint16_t bits_per_sample;
	uint16_t block_align;
	uint32_t sample_rate;
	uint32_t data_offset;
	uint32_t data_size;
};

/**
 * @brief Parse a RIFF/WAVE file opened read-only.
 *
 * Accepts uncompressed PCM (format tag 1, or 0xFFFE with the PCM sub-format
 * GUID), 16-bit samples, mono or stereo.  A streaming data chunk size
 * (0xFFFFFFFF) is clamped to the real file size; a finite data chunk that
 * extends past EOF is rejected as truncated.
 *
 * @param[in,out] file Open file. The final stream position is unspecified.
 * @param[out] info Parsed format and PCM payload location.
 *
 * @retval 0        Success.
 * @retval -ENOTSUP Not PCM16 mono/stereo or invalid extensible sub-format.
 * @retval -EINVAL  Malformed RIFF header or missing chunks.
 * @retval -ENODATA The data chunk is empty.
 * @retval -EIO     Declared data chunk exceeds the file size.
 */
int wav_parse(struct fs_file_t *file, struct wav_info *info);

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
