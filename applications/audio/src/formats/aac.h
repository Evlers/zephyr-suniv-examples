/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_AAC_FILE_H_
#define AUDIO_AAC_FILE_H_

#include <zephyr/media/aac.h>

#include "input.h"
#include "playback_pcm.h"

#if defined(CONFIG_AUDIO_PLAYER_M4A)
#include <zephyr/media/mp4.h>

struct m4a_track {
	union mp4_workspace demux;
	const struct mp4_track *info;
	unsigned int id;
	uint32_t index;
	int64_t cursor;
	int64_t edit;
	int64_t end;
};
#endif

/* A single worker owns the decoder and consumes each borrowed PCM view
 * before decoding another access unit.
 */
struct aac_file {
	struct aac_decoder decoder;
	uint8_t packet[8192];
#if PLAYBACK_BITS == 16
	int16_t samples[AAC_DECODER_PCM16_SAMPLES];
#endif
	const uint8_t *pcm;
	size_t available;
	uint64_t silence;
	enum audio_format format;
	union {
#if defined(CONFIG_AUDIO_PLAYER_M4A)
		struct m4a_track m4a;
#endif
#if defined(CONFIG_AUDIO_PLAYER_ADTS)
		struct {
			uint64_t offset;
			uint8_t config[2];
		} adts;
#endif
	};
};

/**
 * @brief Initialize one AAC-LC track and prime its first audible frame.
 *
 * @param[out] stream Decoder and packet storage.
 * @param[in,out] in Open input file.
 * @param format Detected ADTS or M4A container.
 * @param[out] pcm Decoded PCM format before output conversion.
 * @param[out] duration_ms Edited track length or zero for ADTS.
 *
 * @retval 0 Ready for playback.
 * @retval -EBADMSG No usable audio samples.
 * @return Negative format, file or decoder error.
 */
int aac_file_start(struct aac_file *stream, struct audio_input *in, enum audio_format format,
		   struct pcm_stream_format *pcm, uint32_t *duration_ms);

/**
 * @brief Reset decoder history and replay the same track without reopening it.
 *
 * @param[in,out] stream Active AAC stream.
 * @param[in,out] in Open input file.
 *
 * @retval 0 First PCM frame ready.
 * @return Negative input or decoder error.
 */
int aac_file_rewind(struct aac_file *stream, struct audio_input *in);

/**
 * @brief Copy the next span of PCM, retaining any unused samples.
 *
 * @param[in,out] stream Primed stream.
 * @param[in,out] in Open input file.
 * @param[out] dst PCM destination.
 * @param size Capacity in whole PCM frames, expressed in bytes.
 * @param[out] written Valid byte count.
 *
 * @retval 0 PCM returned and the stream advanced to the next span or EOF.
 * @return Negative input or decoder error.
 */
int aac_file_read(struct aac_file *stream, struct audio_input *in, uint8_t *dst, size_t size,
		  size_t *written);

#endif /* AUDIO_AAC_FILE_H_ */
