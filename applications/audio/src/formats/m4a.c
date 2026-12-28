/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include "aac_internal.h"
#include "pcm_timeline.h"

int m4a_open(struct aac_file *stream, struct audio_input *in, uint32_t *duration_ms)
{
	struct m4a_track *track = &stream->m4a;
	int count = mp4_open(&track->demux, audio_read_at, in, in->size);

	if (count < 0) {
		return count;
	}
	const struct mp4_track *info = NULL;

	for (int i = 0; i < count; ++i) {
		const struct mp4_track *candidate = mp4_track_get(&track->demux, i);

		if (candidate && candidate->codec == MP4_AAC) {
			info = candidate;
			track->id = i;
			break;
		}
	}
	if (!info) {
		return -ENOTSUP;
	}
	int rc = media_validate_time(info);

	if (rc) {
		return rc;
	}
	rc = aac_decoder_configure(&stream->decoder, info->audio_config, info->audio_config_size);
	if (rc) {
		return rc;
	}

	/* The MP4 channel count can be a placeholder. Trust the AAC config. */
	uint32_t rate = aac_decoder_sample_rate(&stream->decoder);

	track->info = info;
	track->index = 0;
	track->cursor = 0;
	track->edit = media_rescale(info->edit_start, info->movie_timescale, rate);
	track->end = media_rescale(track_edit_end_us(info), 1000000, rate);
	if (track->end <= track->edit) {
		return -EBADMSG;
	}
	*duration_ms = media_rescale(track->end, rate, 1000);
	return 0;
}

int m4a_next(struct aac_file *stream, struct audio_input *in)
{
	struct m4a_track *track = &stream->m4a;
	const struct mp4_track *info = track->info;
	uint32_t rate = aac_decoder_sample_rate(&stream->decoder);
	size_t stride = aac_decoder_channels(&stream->decoder) * (PLAYBACK_BITS == 16 ? 2U : 3U);

	while (track->index < info->samples && track->cursor < track->end) {
		struct mp4_sample sample;
		int rc = mp4_sample_get(&track->demux, track->id, track->index, &sample);

		if (rc) {
			return rc;
		}
		if (!sample.size || sample.size > sizeof(stream->packet)) {
			return sample.size ? -EMSGSIZE : -EBADMSG;
		}
		if (sample.pts < -(int64_t)UINT32_MAX ||
		    sample.pts > (int64_t)info->duration + UINT32_MAX) {
			return -EOVERFLOW;
		}
		int64_t pos = track->edit + media_rescale(sample.pts - info->edit_media_time,
							  info->timescale, rate);

		if (pos >= track->end) {
			break;
		}
		rc = audio_read_at(in, sample.offset, stream->packet, sample.size);
		if (rc) {
			return rc;
		}
		/* Even a completely trimmed priming packet contributes to the
		 * overlap-add state of the first audible frame.
		 */
		rc = aac_unpack(stream, sample.size);
		if (rc) {
			return rc;
		}
		track->index++;
		struct pcm_slice slice = pcm_slice_at(pos, AAC_DECODER_FRAME_SAMPLES,
						      sample.duration, info->timescale, rate,
						      track->cursor, track->edit, track->end);

		stream->available = slice.frames * stride;
		if (slice.frames) {
			stream->pcm += slice.skip * stride;
			stream->silence = slice.gap * stride;
			track->cursor += slice.gap + slice.frames;
			break;
		}
	}
	return 0;
}
