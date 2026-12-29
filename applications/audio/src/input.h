/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_INPUT_H_
#define AUDIO_INPUT_H_

#include <stdint.h>
#include <zephyr/fs/fs.h>
#include <zephyr/sys/util.h>

#define AUDIO_FORMATS "WAV" IF_ENABLED(CONFIG_MP3_DECODER, (", MP3")) \
	IF_ENABLED(CONFIG_AUDIO_PLAYER_ADTS, (", AAC")) \
	IF_ENABLED(CONFIG_AUDIO_PLAYER_M4A, (", M4A")) \
	IF_ENABLED(CONFIG_FLAC_DECODER, (", FLAC")) \
	IF_ENABLED(CONFIG_AUDIO_PLAYER_VORBIS, (", Ogg Vorbis")) \
	IF_ENABLED(CONFIG_AUDIO_PLAYER_OPUS, (", Ogg Opus"))

enum audio_format {
	AUDIO_UNKNOWN,
	AUDIO_WAV,
	AUDIO_MP3,
	AUDIO_ADTS,
	AUDIO_M4A,
	AUDIO_FLAC,
	AUDIO_VORBIS,
	AUDIO_OPUS,
};

struct audio_input {
	struct fs_file_t file;
	uint64_t size;
	uint64_t pos;
	uint64_t start;
};

/**
 * @brief Identify the container and locate the first elementary stream frame.
 *
 * @param[in,out] in Open, seekable file.
 * @param[out] format Detected file type.
 *
 * @retval 0 File recognized.
 * @retval -EBADMSG Invalid or truncated metadata.
 * @retval -ENOTSUP Unrecognized input.
 * @return Negative filesystem error on failure.
 */
int audio_probe(struct audio_input *in, enum audio_format *format);

/**
 * @brief Read an exact range for a container parser or a PCM payload.
 *
 * @param ctx Pointer to the worker-owned audio input.
 * @param offset Absolute file offset in bytes.
 * @param[out] dst Destination buffer.
 * @param bytes Required byte count.
 *
 * @retval 0 Complete read.
 * @retval -EIO The range extends beyond EOF.
 * @retval -ECANCELED Stop requested.
 * @return Negative filesystem error on failure.
 */
int audio_read_at(void *ctx, uint64_t offset, void *dst, size_t bytes);

#endif /* AUDIO_INPUT_H_ */
