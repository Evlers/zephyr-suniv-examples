/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "source.h"

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
extern const uint8_t ddr_fat_image_start[];
extern const uint8_t ddr_fat_image_end[];

static int audio_ddr_fat_init(void)
{
	uintptr_t dst = (uintptr_t)DT_REG_ADDR(DT_NODELABEL(ddr_fat_mem));
	size_t region = (size_t)DT_REG_SIZE(DT_NODELABEL(ddr_fat_mem));
	size_t len = (size_t)(ddr_fat_image_end - ddr_fat_image_start);

	if (len > region) {
		printk("audio: DDR FAT image too large (%u > %u)\n",
		       (unsigned int)len, (unsigned int)region);
		return -EFBIG;
	}
	memcpy((void *)dst, ddr_fat_image_start, len);
	printk("audio: DDR FAT image %u bytes @ 0x%08x\n", (unsigned int)len,
	       (unsigned int)dst);
	return 0;
}
#else
static int audio_ddr_fat_init(void)
{
	return 0;
}
#endif

int audio_storage_init(void)
{
	int ret = audio_ddr_fat_init();

	return ret != 0 ? ret : media_volume_init();
}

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
