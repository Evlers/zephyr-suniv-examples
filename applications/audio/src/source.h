/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_SOURCE_H_
#define AUDIO_SOURCE_H_

#include <stdbool.h>
#include <stdint.h>

#include "formats/mp3.h"
#include "formats/wav.h"
#include "media_volume.h"

/* Owned by the playback worker from open through close. */
struct audio_source {
	struct fs_file_t file;
	enum media_volume_id volume;
	struct wav_info wav;
	struct mp3_file mp3;
	struct pcm_converter converter;
	uint8_t staging[4096] __aligned(8);
	size_t input_frame;
	size_t output_frame;
	bool direct;
	uint32_t sample_rate;
	uint32_t duration_ms;
	uint8_t channels;
	bool compressed;
	uint64_t remaining;
	uint32_t loops;
	uint64_t bytes;
	bool loop;
};

/**
 * @brief Pin a volume, prepare a WAV or MP3 stream.
 *
 * @param[out] source Reader to initialize. Close it once on success.
 * @param path Absolute path on a managed volume.
 * @param loop True to rewind at the end of the data chunk.
 *
 * @retval 0 Reader ready.
 * @return Negative volume, filesystem, format or decoder error.
 */
int audio_source_open(struct audio_source *source, const char *path, bool loop);

/**
 * @brief Read one output PCM block and pad a short final block with zeros.
 *
 * @param[in,out] source Open reader and payload counters.
 * @param[out] block Destination PCM buffer.
 * @param size Block capacity in bytes, a multiple of the output PCM frame.
 * @param[out] last True when this block ends non-looping playback.
 *
 * @retval 0 One block is ready.
 * @retval -EINVAL Invalid or unaligned block size.
 * @retval -ENODATA No more blocks remain in a non-looping stream.
 * @retval -EIO The file ended before its declared payload.
 * @return Other negative filesystem or decoder error.
 */
int audio_source_read(struct audio_source *source, uint8_t *block, size_t size, bool *last);

/**
 * @brief Close the file and release its volume even if closing fails.
 *
 * @param[in,out] source Reader returned by audio_source_open().
 *
 * @retval 0 File closed.
 * @return Negative filesystem error.
 */
int audio_source_close(struct audio_source *source);

#endif /* AUDIO_SOURCE_H_ */
