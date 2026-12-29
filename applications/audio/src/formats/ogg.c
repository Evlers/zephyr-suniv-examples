/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "ogg.h"

/* A page contains a fixed header, up to 255 lacing values and their payload. */
#define MAX_PAGE_BYTES (27U + 255U + 255U * 255U)

static int identify(const ogg_page *page, enum audio_format *format)
{
	if (!ogg_page_bos(page) || ogg_page_continued(page) || ogg_page_packets(page) != 1) {
		return -EBADMSG;
	}
	if (page->body_len >= 8 && !memcmp(page->body, "OpusHead", 8)) {
		*format = AUDIO_OPUS;
	} else if (page->body_len >= 7 && !memcmp(page->body, "\x01vorbis", 7)) {
		*format = AUDIO_VORBIS;
	} else {
		return -ENOTSUP;
	}
	return 0;
}

/* The file APIs can report normal EOF on a truncated stream. Require an
 * intact EOS page ending exactly at the file boundary before trusting totals.
 */
static int check_page(struct audio_input *in, size_t window, enum audio_format *format)
{
	ogg_sync_state sync;
	ogg_page page;
	size_t size = MIN(in->size, window);
	uint64_t offset = format ? 0 : in->size - size;
	int rc;

	ogg_sync_init(&sync);
	char *data = ogg_sync_buffer(&sync, size);

	if (!data) {
		rc = -ENOMEM;
		goto out;
	}
	rc = audio_read_at(in, offset, data, size);
	if (rc) {
		goto out;
	}
	ogg_sync_wrote(&sync, size);
	rc = -EBADMSG;
	if (format) {
		if (ogg_sync_pageout(&sync, &page) == 1) {
			rc = identify(&page, format);
		}
	} else {
		int result;

		/* The tail window may begin in the middle of a packet. */
		while ((result = ogg_sync_pageout(&sync, &page)) != 0) {
			if (result > 0 && ogg_page_eos(&page) &&
			    page.body + page.body_len == (unsigned char *)data + size) {
				rc = 0;
				break;
			}
		}
	}
out:
	ogg_sync_clear(&sync);
	return rc;
}

int ogg_file_probe(struct audio_input *in, enum audio_format *format)
{
	/* Both codecs require their identification packet on its own page. */
	int rc = check_page(in, 4096, format);

	if (!rc) {
		rc = check_page(in, 4096, NULL);
		if (rc == -EBADMSG && in->size > 4096) {
			rc = check_page(in, MAX_PAGE_BYTES, NULL);
		}
	}
	return rc;
}

static int read_bytes(struct ogg_file *stream, void *dst, size_t bytes)
{
	if (!stream->error && bytes) {
		stream->error = audio_read_at(stream->input, stream->offset, dst, bytes);
	}
	if (stream->error) {
		return -1;
	}
	stream->offset += bytes;
	return (int)bytes;
}

static int seek_bytes(struct ogg_file *stream, int64_t delta, int whence)
{
	int64_t size = stream->input->size;
	int64_t base;

	switch (whence) {
	case SEEK_SET:
		base = 0;
		break;
	case SEEK_CUR:
		base = stream->offset;
		break;
	case SEEK_END:
		base = size;
		break;
	default:
		return -1;
	}
	if (delta < -base || delta > size - base || stream->error) {
		return -1;
	}
	stream->offset = base + delta;
	return 0;
}

#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
static size_t vorbis_read(void *dst, size_t size, size_t count, void *ctx)
{
	struct ogg_file *stream = ctx;

	if (!size || !count) {
		return 0;
	}
	count = MIN(count, (stream->input->size - stream->offset) / size);
	count = MIN(count, INT_MAX / size);
	if (read_bytes(stream, dst, count * size) < 0) {
		/* Tremor distinguishes a failed fread from EOF through errno. */
		errno = EIO;
		return 0;
	}
	return count;
}

static int vorbis_seek(void *ctx, ogg_int64_t offset, int whence)
{
	return seek_bytes(ctx, offset, whence);
}

static long vorbis_tell(void *ctx)
{
	return ((struct ogg_file *)ctx)->offset;
}

static int open_vorbis(struct ogg_file *stream, struct pcm_stream_format *pcm)
{
	const ov_callbacks io = {
		.read_func = vorbis_read,
		.seek_func = vorbis_seek,
		.tell_func = vorbis_tell,
	};
	OggVorbis_File *vf = &stream->vorbis;

	if (stream->input->size > LONG_MAX) {
		return -EFBIG;
	}
	if (ov_open_callbacks(stream, vf, NULL, 0, io)) {
		return -EBADMSG;
	}
	stream->codec = AUDIO_VORBIS;
	long links = ov_streams(vf);

	for (long i = 0; i < links; ++i) {
		const vorbis_info *info = ov_info(vf, i);

		if (!info || info->rate <= 0 || (uint64_t)info->rate > UINT32_MAX ||
		    info->channels < 1) {
			return -EBADMSG;
		}
		if (info->channels > 2 || (i && (info->rate != pcm->sample_rate ||
						 info->channels != pcm->channels))) {
			return -ENOTSUP;
		}
		pcm->sample_rate = info->rate;
		pcm->channels = info->channels;
	}
	int64_t frames = ov_pcm_total(vf, -1);

	if (links < 1 || frames <= 0) {
		return -EBADMSG;
	}
	stream->frames = frames;
	return 0;
}
#endif

#if defined(CONFIG_AUDIO_PLAYER_OPUS)
static int opus_read(void *ctx, unsigned char *dst, int bytes)
{
	struct ogg_file *stream = ctx;

	if (bytes < 0) {
		return -1;
	}
	return read_bytes(stream, dst, MIN((size_t)bytes, stream->input->size - stream->offset));
}

static int opus_seek(void *ctx, opus_int64 offset, int whence)
{
	return seek_bytes(ctx, offset, whence);
}

static opus_int64 opus_tell(void *ctx)
{
	return ((struct ogg_file *)ctx)->offset;
}

static int open_opus(struct ogg_file *stream, struct pcm_stream_format *pcm)
{
	static const OpusFileCallbacks io = {
		.read = opus_read,
		.seek = opus_seek,
		.tell = opus_tell,
	};
	int error;

	stream->opus = op_open_callbacks(stream, &io, NULL, 0, &error);
	if (!stream->opus) {
		return error == OP_EIMPL ? -ENOTSUP : -EBADMSG;
	}
	stream->codec = AUDIO_OPUS;
	int links = op_link_count(stream->opus);

	for (int i = 0; i < links; ++i) {
		int channels = op_channel_count(stream->opus, i);

		if (channels < 1) {
			return -EBADMSG;
		}
		if (channels > 2 || (i && channels != pcm->channels)) {
			return -ENOTSUP;
		}
		pcm->channels = channels;
	}
	int64_t frames = op_pcm_total(stream->opus, -1);

	if (links < 1 || frames <= 0) {
		return -EBADMSG;
	}
	pcm->sample_rate = 48000;
	stream->frames = frames;
	return 0;
}
#endif

int ogg_file_start(struct ogg_file *stream, struct audio_input *in, enum audio_format codec,
		   struct pcm_stream_format *pcm, uint32_t *duration_ms)
{
	int rc;

	stream->input = in;
	*pcm = (struct pcm_stream_format){.format = PCM_S16_LE, .valid_bits = 16};
	switch (codec) {
#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
	case AUDIO_VORBIS:
		rc = open_vorbis(stream, pcm);
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_OPUS)
	case AUDIO_OPUS:
		rc = open_opus(stream, pcm);
		break;
#endif
	default:
		return -ENOTSUP;
	}
	if (stream->error || rc) {
		return stream->error ? stream->error : rc;
	}
	stream->channels = pcm->channels;
	stream->remaining = stream->frames;
	uint64_t limit = (uint64_t)UINT32_MAX * pcm->sample_rate / 1000;

	*duration_ms = stream->frames > limit ? UINT32_MAX :
		       stream->frames * 1000 / pcm->sample_rate;
	return 0;
}

int ogg_file_rewind(struct ogg_file *stream)
{
	int rc;

	switch (stream->codec) {
#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
	case AUDIO_VORBIS:
		rc = ov_pcm_seek(&stream->vorbis, 0);
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_OPUS)
	case AUDIO_OPUS:
		rc = op_pcm_seek(stream->opus, 0);
		break;
#endif
	default:
		return -EINVAL;
	}
	if (stream->error || rc) {
		return stream->error ? stream->error : -EBADMSG;
	}
	stream->remaining = stream->frames;
	return 0;
}

int ogg_file_read(struct ogg_file *stream, uint8_t *dst, size_t *bytes)
{
	size_t stride = sizeof(int16_t) * stream->channels;
	int capacity = MIN(*bytes, INT_MAX);
	long count;

	switch (stream->codec) {
#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
	case AUDIO_VORBIS:
		count = ov_read(&stream->vorbis, (char *)dst, capacity, NULL);
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_OPUS)
	case AUDIO_OPUS:
		/* op_read takes a sample capacity but returns frames per channel. */
		count = op_read(stream->opus, (opus_int16 *)dst, capacity / sizeof(int16_t), NULL);
		if (count > 0) {
			count *= stride;
		}
		break;
#endif
	default:
		return -EINVAL;
	}
	if (stream->error) {
		return stream->error;
	}
	if (count <= 0 || count > capacity || count % stride ||
	    count / stride > stream->remaining) {
		return -EBADMSG;
	}
	stream->remaining -= count / stride;
	*bytes = count;
	return 0;
}

void ogg_file_close(struct ogg_file *stream)
{
	switch (stream->codec) {
#if defined(CONFIG_AUDIO_PLAYER_VORBIS)
	case AUDIO_VORBIS:
		ov_clear(&stream->vorbis);
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_OPUS)
	case AUDIO_OPUS:
		op_free(stream->opus);
		break;
#endif
	default:
		break;
	}
	stream->codec = AUDIO_UNKNOWN;
}
