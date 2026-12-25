/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "source.h"
#include "playback_pcm.h"

int audio_source_close(struct audio_source *source)
{
	int ret = fs_close(&source->file);

	media_volume_release(source->volume);
	source->volume = MEDIA_VOLUME_NONE;
	return ret;
}

static bool is_mp3(const char *path)
{
	const char *ext = strrchr(path, '.');

	return ext && (ext[1] == 'm' || ext[1] == 'M') &&
	       (ext[2] == 'p' || ext[2] == 'P') && ext[3] == '3' && !ext[4];
}

static int prepare(struct audio_source *source)
{
	struct pcm_stream_format in;
	int ret;

	if (source->compressed) {
		ret = mp3_file_start(&source->mp3, &source->file);
		if (ret) {
			return ret;
		}
		in = (struct pcm_stream_format){
			.sample_rate = source->mp3.rate,
			.channels = source->mp3.channels,
			.format = PCM_S16_LE,
			.valid_bits = 16,
		};
	} else {
		ret = wav_file_start(&source->file, &source->wav);
		if (ret) {
			return ret;
		}
		in = source->wav.pcm;
		source->remaining = source->wav.data_size;
		uint64_t frames = source->remaining / source->wav.block_align;
		uint64_t seconds = frames / in.sample_rate;

		if (seconds > UINT32_MAX / 1000U) {
			source->duration_ms = UINT32_MAX;
		} else {
			uint64_t ms = seconds * 1000U +
				      (frames % in.sample_rate) * 1000U / in.sample_rate;

			source->duration_ms = MIN(ms, UINT32_MAX);
		}
	}
	if (in.channels > 2 || (in.channel_mask &&
	    in.channel_mask != (in.channels == 2 ? 3U : 4U))) {
		return -ENOTSUP;
	}
	struct pcm_stream_format out = playback_format(in.sample_rate, in.channels);

	source->sample_rate = in.sample_rate;
	source->channels = in.channels;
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

	source->compressed = is_mp3(path);
	source->loop = loop;
	ret = prepare(source);
	if (ret != 0) {
		if (ret != -ECANCELED) {
			printk("audio: %s: %s stream open failed: %d\n", path,
			       source->compressed ? "MP3" : "WAV", ret);
		}
		(void)audio_source_close(source);
	}
	return ret;
}

static int rewind_source(struct audio_source *source)
{
	int ret = fs_seek(&source->file, source->compressed ? 0 : source->wav.data_offset,
			  FS_SEEK_SET);

	if (ret != 0) {
		return ret;
	}
	if (source->compressed) {
		ret = mp3_file_start(&source->mp3, &source->file);
		if (ret != 0) {
			return ret;
		}
		if (source->mp3.rate != source->sample_rate ||
		    source->mp3.channels != source->channels) {
			return -ENOTSUP;
		}
	} else {
		source->remaining = source->wav.data_size;
	}
	source->loops++;
	return 0;
}

static bool at_end(const struct audio_source *source)
{
	return source->compressed ? !source->mp3.available : !source->remaining;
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
	size_t bytes = frames * source->input_frame;

	if (source->compressed) {
		ret = mp3_file_read(&source->mp3, &source->file, input, bytes, &bytes);
	} else {
		bytes = MIN(bytes, source->remaining);
		ret = wav_read_exact(&source->file, input, bytes);
		if (!ret) {
			source->remaining -= bytes;
		}
	}
	if (ret || !bytes || bytes % source->input_frame) {
		return ret ? ret : -EIO;
	}
	frames = bytes / source->input_frame;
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

		if (at_end(source)) {
			if (!source->loop) {
				break;
			}
			ret = rewind_source(source);
			if (ret != 0) {
				return ret;
			}
		}
		ret = read_frames(source, block + done, size - done, &bytes);
		if (ret) {
			return ret;
		}
		done += bytes;
		/* Reuse a complete short WAV already in this block. Leave any
		 * partial repeat to the file reader so its position stays exact.
		 */
		if (source->loop && !source->compressed && !source->remaining) {
			uint64_t frames = source->wav.data_size / source->input_frame;

			if (frames > done / source->output_frame) {
				continue;
			}
			size_t period = (size_t)frames * source->output_frame;

			while (done >= period && size - done >= period) {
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
	*last = !source->loop && at_end(source);
	return 0;
}
