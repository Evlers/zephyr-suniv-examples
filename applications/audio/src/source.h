/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_SOURCE_H_
#define AUDIO_SOURCE_H_

#include <stdbool.h>
#include <stdint.h>

#include "input.h"
#if defined(CONFIG_FLAC_DECODER)
#include "formats/flac.h"
#endif
#if defined(CONFIG_MP3_DECODER)
#include "formats/mp3.h"
#endif
#if defined(CONFIG_AUDIO_PLAYER_AAC)
#include "formats/aac.h"
#endif
#if defined(CONFIG_AUDIO_PLAYER_OGG)
#include "formats/ogg.h"
#endif
#include "formats/wav.h"
#include "media_volume.h"

/* Owned by the playback worker from open through close. */
struct audio_source {
	struct audio_input input;
	enum media_volume_id volume;
	enum audio_format format;
	union {
		struct wav_file wav;
#if defined(CONFIG_AUDIO_PLAYER_OGG)
		struct ogg_file ogg;
#endif
#if defined(CONFIG_FLAC_DECODER)
		struct flac_file flac;
#endif
#if defined(CONFIG_MP3_DECODER)
		struct mp3_file mp3;
#endif
#if defined(CONFIG_AUDIO_PLAYER_AAC)
		struct aac_file aac;
#endif
	};
	struct pcm_converter converter;
	uint8_t staging[4096] __aligned(8);
	size_t input_frame;
	size_t output_frame;
	bool direct;
	uint32_t sample_rate;
	uint32_t duration_ms;
	uint8_t channels;
	uint32_t loops;
	uint64_t bytes;
	bool loop;
};

/**
 * @brief Identify the container used for playback.
 *
 * @param format Detected file type.
 *
 * @return Static display label.
 */
const char *audio_format_name(enum audio_format format);

/**
 * @brief Pin a volume, detect the input format and prepare playback.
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
