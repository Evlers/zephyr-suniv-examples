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
	int ret;

	if (source->compressed) {
		ret = mp3_file_start(&source->mp3, &source->file);
		if (!ret) {
			source->sample_rate = source->mp3.rate;
			source->channels = source->mp3.channels;
		}
		return ret;
	}

	ret = wav_parse(&source->file, &source->wav);
	if (ret) {
		return ret;
	}
	source->remaining = source->wav.data_size;
	source->sample_rate = source->wav.sample_rate;
	source->channels = source->wav.channels;
	source->duration_ms = (uint64_t)source->remaining * 1000U /
			      ((uint64_t)source->sample_rate * source->wav.block_align);
	return fs_seek(&source->file, source->wav.data_offset, FS_SEEK_SET);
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

int audio_source_read(struct audio_source *source, uint8_t *block, size_t size, bool *last)
{
	size_t done = 0;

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
		if (source->compressed) {
			ret = mp3_file_read(&source->mp3, &source->file, block + done,
					    size - done, &bytes);
		} else {
			bytes = MIN(size - done, (size_t)source->remaining);
			ret = wav_read_exact(&source->file, block + done, bytes);
			if (!ret) {
				source->remaining -= bytes;
			}
		}
		if (ret != 0 || !bytes) {
			return ret ? ret : -EIO;
		}
		done += bytes;
		/* Reuse a complete short WAV already in this block. Leave any
		 * partial repeat to the file reader so its position stays exact.
		 */
		if (source->loop && !source->compressed && !source->remaining) {
			size_t period = source->wav.data_size;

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
