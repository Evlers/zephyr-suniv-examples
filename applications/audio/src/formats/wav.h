/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_WAV_H_
#define AUDIO_WAV_H_

#include <zephyr/media/wav.h>

#include "input.h"

struct wav_file {
	struct wav_info info;
	uint64_t remaining;
};

/**
 * @brief Read the WAV metadata and locate the PCM data chunk.
 *
 * @param[in,out] in Open input file.
 * @param[out] wav Stream metadata and initial payload length.
 * @param[out] duration_ms Duration in milliseconds, saturated at UINT32_MAX.
 *
 * @retval 0 Ready for playback.
 * @return Negative parser or filesystem error.
 */
int wav_file_start(struct audio_input *in, struct wav_file *wav, uint32_t *duration_ms);

/**
 * @brief Read complete PCM frames up to the end of the data chunk.
 *
 * @param[in,out] in Open input file.
 * @param[in,out] wav Stream metadata and remaining bytes.
 * @param[out] dst Destination buffer.
 * @param[in,out] bytes Requested and returned byte count, aligned to PCM frames.
 *
 * @retval 0 Read complete.
 * @return Negative filesystem error.
 */
int wav_file_read(struct audio_input *in, struct wav_file *wav, uint8_t *dst, size_t *bytes);

#endif /* AUDIO_WAV_H_ */
