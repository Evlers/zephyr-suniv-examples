/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include "flac.h"

static int read_at(void *ctx, uint64_t offset, void *dst, size_t bytes)
{
	struct audio_input *in = ctx;

	return audio_read_at(in, in->start + offset, dst, bytes);
}

static int next_block(struct flac_file *stream)
{
	const int32_t *samples;
	size_t frames;
	int rc = flac_reader_next(stream->reader, &samples, &frames);

	if (rc) {
		return rc;
	}
	stream->pcm = (const uint8_t *)samples;
	stream->available = frames * stream->info.channels * sizeof(*samples);
	return 0;
}

void flac_file_close(struct flac_file *stream)
{
	flac_reader_close(stream->reader);
	stream->reader = NULL;
	stream->pcm = NULL;
	stream->available = 0;
}

static int prime(struct flac_file *stream, struct audio_input *in)
{
	int rc = flac_reader_open(&stream->reader, read_at, in, in->size - in->start,
				  IS_ENABLED(CONFIG_AUDIO_PLAYER_FLAC_MD5), &stream->info);

	if (rc) {
		return rc;
	}
	if (stream->info.channels > 2) {
		return -ENOTSUP;
	}
	rc = next_block(stream);
	if (rc) {
		return rc;
	}
	return stream->available ? 0 : -EBADMSG;
}

int flac_file_start(struct flac_file *stream, struct audio_input *in,
		    struct pcm_stream_format *pcm, uint32_t *duration_ms)
{
	int rc = prime(stream, in);

	if (rc) {
		return rc;
	}
	const struct flac_info *info = &stream->info;

	*pcm = (struct pcm_stream_format){
		.sample_rate = info->sample_rate,
		.channels = info->channels,
		.format = PCM_S32_LE,
		.valid_bits = info->bits_per_sample,
		.alignment = PCM_LSB,
	};
	*duration_ms = MIN(info->total_frames * 1000U / info->sample_rate, UINT32_MAX);
	return 0;
}

int flac_file_rewind(struct flac_file *stream, struct audio_input *in)
{
	struct flac_info previous = stream->info;

	flac_file_close(stream);
	int rc = prime(stream, in);

	if (rc) {
		return rc;
	}
	if (stream->info.sample_rate != previous.sample_rate ||
	    stream->info.channels != previous.channels ||
	    stream->info.bits_per_sample != previous.bits_per_sample) {
		return -ENOTSUP;
	}
	return 0;
}

int flac_file_read(struct flac_file *stream, uint8_t *dst, size_t *bytes)
{
	*bytes = MIN(*bytes, stream->available);
	memcpy(dst, stream->pcm, *bytes);
	stream->pcm += *bytes;
	stream->available -= *bytes;
	/* Report exact-block EOF and any digest error before publishing the last block. */
	return stream->available ? 0 : next_block(stream);
}
