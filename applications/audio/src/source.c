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

	ret = wav_parse(&source->file, &source->format);
	if (ret == 0) {
		ret = fs_seek(&source->file, source->format.data_offset, FS_SEEK_SET);
	}
	if (ret != 0) {
		printk("audio: %s: WAV header or payload seek failed: %d\n", path, ret);
		(void)audio_source_close(source);
		return ret;
	}

	source->remaining = source->format.data_size;
	source->loop = loop;
	return 0;
}

int audio_source_read(struct audio_source *source, uint8_t *block, size_t size, bool *last)
{
	size_t bytes;
	int ret;

	if (source->remaining == 0U) {
		if (!source->loop) {
			return -ENODATA;
		}
		ret = fs_seek(&source->file, source->format.data_offset, FS_SEEK_SET);
		if (ret != 0) {
			return ret;
		}
		source->remaining = source->format.data_size;
		source->loops++;
	}

	bytes = MIN(size, (size_t)source->remaining);
	ret = wav_read_exact(&source->file, block, bytes);
	if (ret != 0) {
		return ret;
	}
	if (bytes < size) {
		memset(block + bytes, 0, size - bytes);
	}
	source->remaining -= bytes;
	source->bytes += bytes;
	*last = !source->loop && source->remaining == 0U;
	return 0;
}
