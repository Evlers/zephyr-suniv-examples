/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Feed arbitrary FAT reads to the streaming decoder.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "mp3.h"
#include "pcm_output.h"

static int next_frame(struct mp3_file *stream, struct fs_file_t *file)
{
	struct mp3_result result;

	for (;;) {
		if (stream->pos == stream->end) {
			ssize_t n;

			/* Long tags or damaged input must not hold off audio stop. */
			if (pcm_output_cancelled()) {
				return -ECANCELED;
			}
			n = fs_read(file, stream->input, sizeof(stream->input));
			if (n < 0) {
				return (int)n;
			}
			stream->pos = 0;
			stream->end = n;
		}

		size_t left = stream->end - stream->pos;
		const uint8_t *data = left ? stream->input + stream->pos : NULL;
		int ret = mp3_decoder_decode(&stream->decoder, data, left, stream->pcm,
					     ARRAY_SIZE(stream->pcm), &result);

		if (ret < 0) {
			return ret;
		}
		stream->pos += result.consumed;
		if (result.samples) {
			stream->offset = 0;
			stream->available = result.samples * sizeof(int16_t);
			stream->rate = result.sample_rate;
			stream->channels = result.channels;
			return 0;
		}
	}
}

int mp3_file_start(struct mp3_file *stream, struct fs_file_t *file)
{
	int ret;

	stream->pos = 0;
	stream->end = 0;
	stream->available = 0;
	ret = mp3_decoder_init(&stream->decoder);
	if (ret == 0) {
		ret = next_frame(stream, file);
	}
	return ret == -ENODATA ? -EBADMSG : ret;
}

int mp3_file_read(struct mp3_file *stream, struct fs_file_t *file, uint8_t *block,
		  size_t size, size_t *written)
{
	*written = 0;
	while (*written < size) {
		size_t n = MIN(size - *written, stream->available);

		memcpy(block + *written, (uint8_t *)stream->pcm + stream->offset, n);
		*written += n;
		stream->offset += n;
		stream->available -= n;
		if (!stream->available) {
			/* Look ahead even on an exact block boundary to publish EOF
			 * with the last PCM block, without inserting a silence block.
			 */
			int ret = next_frame(stream, file);

			if (ret != 0) {
				return ret == -ENODATA ? 0 : ret;
			}
		}
	}
	return 0;
}
