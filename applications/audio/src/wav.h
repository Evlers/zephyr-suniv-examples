/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal RIFF/WAVE PCM16 header parser for the audio example.
 */

#ifndef AUDIO_WAV_H_
#define AUDIO_WAV_H_

#include <stdbool.h>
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
 * @param file  Open file; the stream position is left unspecified.
 * @param info  Parsed format and PCM payload location.
 *
 * @retval 0        Success.
 * @retval -ENOTSUP Not PCM16 mono/stereo or invalid extensible sub-format.
 * @retval -EINVAL  Malformed RIFF header or missing chunks.
 * @retval -ENODATA The data chunk is empty.
 * @retval -EIO     Declared data chunk exceeds the file size.
 */
int wav_parse(struct fs_file_t *file, struct wav_info *info);

/**
 * @brief Check whether the suniv codec DAC supports a sample rate.
 *
 * @param sample_rate Sample rate in Hz.
 *
 * @retval true  The codec driver supports this rate.
 * @retval false The rate is not in the supported set.
 */
bool wav_rate_supported(uint32_t sample_rate);

#endif /* AUDIO_WAV_H_ */
