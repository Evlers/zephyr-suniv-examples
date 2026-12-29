/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_OGG_FILE_H_
#define AUDIO_OGG_FILE_H_

#include <zephyr/media/pcm.h>

#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
#include <tremor/ivorbisfile.h>
#endif
#if defined(CONFIG_AUDIO_PLAYER_OPUS)
#include <opusfile.h>
#endif

#include "input.h"

struct ogg_file {
	struct audio_input *input;
	uint64_t offset;
	int error;
	enum audio_format codec;
	union {
#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
		OggVorbis_File vorbis;
#endif
#if defined(CONFIG_AUDIO_PLAYER_OPUS)
		OggOpusFile *opus;
#endif
	};
	uint64_t frames;
	uint64_t remaining;
	uint8_t channels;
};

/**
 * @brief Identify the first logical stream by its Ogg identification packet.
 *
 * @param[in,out] in Open, seekable file.
 * @param[out] format Detected codec.
 *
 * @retval 0 Codec recognized.
 * @return Negative input, allocation or format error.
 */
int ogg_file_probe(struct audio_input *in, enum audio_format *format);

/**
 * @brief Open a seekable Ogg file and check every link before playback.
 *
 * @param[out] stream Zeroed playback state. Close even on failure.
 * @param[in,out] in Open file retained until close.
 * @param codec Detected codec.
 * @param[out] pcm Decoded PCM format.
 * @param[out] duration_ms Total playback duration in milliseconds.
 *
 * @retval 0 Decoder ready.
 * @retval -ENOTSUP Disabled codec or unsupported channel or rate change.
 * @return Negative file or decoder error.
 */
int ogg_file_start(struct ogg_file *stream, struct audio_input *in, enum audio_format codec,
		   struct pcm_stream_format *pcm, uint32_t *duration_ms);

/**
 * @brief Seek to the first audible sample.
 *
 * @param[in,out] stream Open decoder.
 *
 * @retval 0 Ready for the next pass.
 * @return Negative file or decoder error.
 */
int ogg_file_rewind(struct ogg_file *stream);

/**
 * @brief Decode complete interleaved frames.
 *
 * @param[in,out] stream Open decoder.
 * @param[out] dst PCM destination aligned for 16-bit samples.
 * @param[in,out] bytes Capacity on entry and valid byte count on success.
 *
 * @retval 0 One or more frames decoded.
 * @return Negative file or decoder error.
 */
int ogg_file_read(struct ogg_file *stream, uint8_t *dst, size_t *bytes);

/**
 * @brief Release an opened or partially initialized decoder.
 *
 * @param[in,out] stream Playback state.
 */
void ogg_file_close(struct ogg_file *stream);

#endif /* AUDIO_OGG_FILE_H_ */
