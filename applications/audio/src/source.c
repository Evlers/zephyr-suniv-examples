/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "pcm_output.h"
#include "source.h"
#include "playback_pcm.h"

int audio_source_close(struct audio_source *source)
{
	audio_reader_close(source->reader);
	source->reader = NULL;
	int ret = fs_close(&source->file);

	media_volume_release(source->volume);
	source->volume = MEDIA_VOLUME_NONE;
	return ret;
}

static int file_read_at(void *ctx, uint64_t offset, void *dst, size_t bytes)
{
	struct audio_source *source = ctx;
	uint8_t *p = dst;

	if (pcm_output_cancelled()) {
		return -ECANCELED;
	}
	if (offset != source->pos) {
		int rc = fs_seek(&source->file, (off_t)offset, FS_SEEK_SET);

		if (rc) {
			return rc;
		}
		source->pos = offset;
	}
	while (bytes) {
		ssize_t n = fs_read(&source->file, p, bytes);

		if (n <= 0) {
			return n < 0 ? (int)n : -EIO;
		}
		source->pos += n;
		p += n;
		bytes -= n;
		if (bytes && pcm_output_cancelled()) {
			return -ECANCELED;
		}
	}
	return 0;
}

static int prepare(struct audio_source *source)
{
	int ret = fs_seek(&source->file, 0, FS_SEEK_END);

	if (ret) {
		return ret;
	}
	off_t size = fs_tell(&source->file);

	if (size < 0) {
		return (int)size;
	}
	source->pos = size;
	ret = audio_reader_open(&source->reader, file_read_at, source, size);
	if (ret) {
		return ret;
	}
	struct pcm_stream_format in = audio_reader_get_info(source->reader)->pcm;

	if (in.channels > 2 || (in.channel_mask &&
	    in.channel_mask != (in.channels == 2 ? 3U : 4U))) {
		return -ENOTSUP;
	}
	struct pcm_stream_format out = playback_format(in.sample_rate, in.channels);

	source->input_frame = pcm_frame_bytes(&in);
	source->output_frame = pcm_frame_bytes(&out);
	source->direct = in.format == out.format && in.valid_bits == out.valid_bits &&
			 in.valid_bits == 8U * pcm_sample_bytes(in.format);
	return pcm_converter_init(&source->converter, &in, &out, PCM_MAP_AUTO);
}

int audio_source_open(struct audio_source *source, const char *path, bool loop)
{
	int ret;

	memset(source, 0, sizeof(*source));
	ret = media_volume_acquire(path, &source->volume);
	if (ret != 0) {
		printk("audio: cannot mount volume for %s: %d\n", path, ret);
		return ret;
	}
	fs_file_t_init(&source->file);
	ret = fs_open(&source->file, path, FS_O_READ);
	if (ret != 0) {
		media_volume_release(source->volume);
		printk("audio: open %s failed: %d\n", path, ret);
		return ret;
	}

	source->loop = loop;
	ret = prepare(source);
	if (ret != 0) {
		if (ret != -ECANCELED) {
			printk("audio: %s: stream open failed: %d\n", path, ret);
		}
		(void)audio_source_close(source);
	}
	return ret;
}

/* Read whole source frames and report only valid output bytes. */
static int read_frames(struct audio_source *source, uint8_t *dst, size_t capacity, size_t *written)
{
	size_t frames = capacity / source->output_frame;
	uint8_t *input = source->direct ? dst : source->staging;
	int ret;

	if (!source->direct) {
		frames = MIN(frames, sizeof(source->staging) / source->input_frame);
	}
	ret = audio_reader_read(source->reader, input, frames, &frames);
	if (ret || !frames) {
		return ret ? ret : -EIO;
	}
	*written = frames * source->output_frame;
	if (source->direct) {
		return 0;
	}
	const void *src[] = {input};
	void *out[] = {dst};

	return pcm_convert_frames(&source->converter, src, frames, out, capacity / source->output_frame);
}

int audio_source_read(struct audio_source *source, uint8_t *block, size_t size, bool *last)
{
	size_t done = 0;

	if (!size || !source->output_frame || size % source->output_frame) {
		return -EINVAL;
	}
	while (done < size) {
		size_t bytes;
		int ret;

		if (pcm_output_cancelled()) {
			return -ECANCELED;
		}
		if (audio_reader_eof(source->reader)) {
			if (!source->loop) {
				break;
			}
			ret = audio_reader_seek(source->reader, 0);
			if (ret != 0) {
				return ret;
			}
			source->loops++;
		}
		ret = read_frames(source, block + done, size - done, &bytes);
		if (ret) {
			return ret;
		}
		done += bytes;
		/* Reuse a complete period already in this block. Leave any
		 * partial repeat to the file reader so its position stays exact.
		 */
		if (source->loop && audio_reader_eof(source->reader)) {
			uint64_t frames = audio_reader_tell(source->reader);

			if (!frames || frames > done / source->output_frame) {
				continue;
			}
			size_t period = (size_t)frames * source->output_frame;

			while (size - done >= period) {
				memcpy(block + done, block + done - period, period);
				done += period;
				source->loops++;
			}
		}
	}
	if (!done) {
		return -ENODATA;
	}
	if (done < size) {
		memset(block + done, 0, size - done);
	}
	source->bytes += done;
	*last = !source->loop && audio_reader_eof(source->reader);
	return 0;
}
