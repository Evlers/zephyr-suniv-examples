/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_FLAC_FILE_H_
#define AUDIO_FLAC_FILE_H_

#include <zephyr/media/flac.h>
#include <zephyr/media/pcm.h>

#include "input.h"

struct flac_file {
	struct flac_reader *reader;
	struct flac_info info;
	const uint8_t *pcm;
	size_t available;
};

/**
 * @brief Open a FLAC file and prime the first PCM block.
 *
 * @param[out] stream Playback state, initially zeroed.
 * @param[in,out] in Open file retained until close.
 * @param[out] pcm Source PCM format.
 * @param[out] duration_ms Duration in milliseconds or zero when unknown.
 *
 * @retval 0 Ready for playback.
 * @retval -ENOTSUP More than two channels.
 * @return Negative input or decoder error. Close even on failure.
 */
int flac_file_start(struct flac_file *stream, struct audio_input *in,
		    struct pcm_stream_format *pcm, uint32_t *duration_ms);

/**
 * @brief Reopen a finished stream without releasing the underlying file.
 *
 * @param[in,out] stream Active FLAC playback state.
 * @param[in,out] in Open input file.
 *
 * @retval 0 Ready for another pass.
 * @retval -ENOTSUP Source format changed.
 * @return Negative input or decoder error.
 */
int flac_file_rewind(struct flac_file *stream, struct audio_input *in);

/**
 * @brief Copy whole PCM frames and advance the decoder on block boundaries.
 *
 * @param[in,out] stream Primed stream.
 * @param[out] dst PCM destination.
 * @param[in,out] bytes Frame-aligned capacity and number of bytes returned.
 *
 * @retval 0 PCM returned.
 * @return Negative input or decoder error.
 */
int flac_file_read(struct flac_file *stream, uint8_t *dst, size_t *bytes);

/**
 * @brief Release decoder resources without closing the input file.
 *
 * @param[in,out] stream Active or partially initialized playback state.
 */
void flac_file_close(struct flac_file *stream);

#endif /* AUDIO_FLAC_FILE_H_ */
