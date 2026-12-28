/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "aac_internal.h"

int aac_unpack(struct aac_file *stream, size_t size)
{
	uint32_t frames;
#if PLAYBACK_BITS == 16
	int rc = aac_decoder_decode(&stream->decoder, stream->packet, size,
				    stream->samples, &frames);

	stream->pcm = (const uint8_t *)stream->samples;
#else
	int rc = aac_decoder_decode_pcm24(&stream->decoder, stream->packet, size,
					  &stream->pcm, &frames);
#endif

	if (rc) {
		return rc;
	}
	if (frames != AAC_DECODER_FRAME_SAMPLES) {
		return -EBADMSG;
	}
	stream->available = frames * aac_decoder_channels(&stream->decoder) *
			    (PLAYBACK_BITS == 16 ? 2U : 3U);
	return 0;
}

static int next_frame(struct aac_file *stream, struct audio_input *in)
{
	stream->available = 0;
	switch (stream->format) {
#if defined(CONFIG_AUDIO_PLAYER_ADTS)
	case AUDIO_ADTS:
		return adts_next(stream, in);
#endif
#if defined(CONFIG_AUDIO_PLAYER_M4A)
	case AUDIO_M4A:
		return m4a_next(stream, in);
#endif
	default:
		return -ENOTSUP;
	}
}

static int prime(struct aac_file *stream, struct audio_input *in)
{
	stream->silence = 0;
#if defined(CONFIG_AUDIO_PLAYER_ADTS)
	if (stream->format == AUDIO_ADTS) {
		stream->adts.offset = in->start;
	}
#endif
	int rc = next_frame(stream, in);

	if (rc) {
		return rc;
	}
	return stream->available ? 0 : -EBADMSG;
}

int aac_file_rewind(struct aac_file *stream, struct audio_input *in)
{
#if defined(CONFIG_AUDIO_PLAYER_M4A)
	if (stream->format == AUDIO_M4A) {
		struct m4a_track *track = &stream->m4a;
		int rc = aac_decoder_configure(&stream->decoder, track->info->audio_config,
					       track->info->audio_config_size);

		if (rc) {
			return rc;
		}
		track->index = 0;
		track->cursor = 0;
	}
#endif
	/* ADTS reads the first header again and reconfigures there. */
	return prime(stream, in);
}

int aac_file_start(struct aac_file *stream, struct audio_input *in, enum audio_format format,
		   struct pcm_stream_format *pcm, uint32_t *duration_ms)
{
	int rc = aac_decoder_init(&stream->decoder);

	if (rc) {
		return rc;
	}
	stream->format = format;
	*duration_ms = 0;
#if defined(CONFIG_AUDIO_PLAYER_M4A)
	if (format == AUDIO_M4A) {
		rc = m4a_open(stream, in, duration_ms);

		if (rc) {
			return rc;
		}
	}
#endif
	rc = prime(stream, in);

	if (rc) {
		return rc;
	}
	*pcm = (struct pcm_stream_format){
		.sample_rate = aac_decoder_sample_rate(&stream->decoder),
		.channels = aac_decoder_channels(&stream->decoder),
		.format = PLAYBACK_BITS == 16 ? PCM_S16_LE : PCM_S24_3LE,
		.valid_bits = PLAYBACK_BITS == 16 ? 16 : 24,
	};
	return 0;
}

int aac_file_read(struct aac_file *stream, struct audio_input *in, uint8_t *dst, size_t size,
		  size_t *written)
{
	if (stream->silence) {
		*written = MIN(stream->silence, size);
		memset(dst, 0, *written);
		stream->silence -= *written;
		return 0;
	}
	*written = MIN(stream->available, size);
	memcpy(dst, stream->pcm, *written);
	stream->pcm += *written;
	stream->available -= *written;
	/* Publish EOF with the final block even on an exact DMA boundary. */
	return stream->available ? 0 : next_frame(stream, in);
}
