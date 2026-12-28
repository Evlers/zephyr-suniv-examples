/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_AAC_INTERNAL_H_
#define AUDIO_AAC_INTERNAL_H_

#include "aac.h"

/**
 * @brief Decode the current access unit into the worker's PCM view.
 *
 * @param[in,out] stream Configured stream with packet bytes already loaded.
 * @param size Number of bytes in the access unit.
 *
 * @retval 0 One complete frame decoded.
 * @return Negative decoder error.
 */
int aac_unpack(struct aac_file *stream, size_t size);

/**
 * @brief Read one ADTS frame and reject midstream configuration changes.
 *
 * @param[in,out] stream Decoder and ADTS cursor.
 * @param[in,out] in Open input file.
 *
 * @retval 0 Frame decoded or clean EOF with zero available bytes.
 * @return Negative framing, input or decoder error.
 */
int adts_next(struct aac_file *stream, struct audio_input *in);

/**
 * @brief Open the first AAC track and calculate its presentation interval.
 *
 * @param[in,out] stream Initialized decoder and MP4 workspace.
 * @param[in,out] in Open input file retained until playback ends.
 * @param[out] duration_ms Presentation length in milliseconds.
 *
 * @retval 0 Track ready.
 * @retval -ENOTSUP No supported audio track.
 * @return Negative container, decoder or file error.
 */
int m4a_open(struct aac_file *stream, struct audio_input *in, uint32_t *duration_ms);

/**
 * @brief Decode through priming samples and apply the track's edit list.
 *
 * @param[in,out] stream Decoder and track cursor.
 * @param[in,out] in Open input file.
 *
 * @retval 0 Frame ready or clean EOF with zero available bytes.
 * @return Negative container, decoder or file error.
 */
int m4a_next(struct aac_file *stream, struct audio_input *in);

#endif /* AUDIO_AAC_INTERNAL_H_ */
