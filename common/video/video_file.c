/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared playback file handling for the video application.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>

#if defined(CONFIG_FILE_SYSTEM)
#include <zephyr/fs/fs.h>
#endif

#include "media_volume.h"
#include "video_file.h"

int video_file_open(struct video_file *source, const char *path)
{
	int ret;

	if (!source || !path) {
		return -EINVAL;
	}
	memset(source, 0, sizeof(*source));
#if defined(CONFIG_FILE_SYSTEM)
	ret = media_volume_acquire(path, &source->volume);
	if (ret != 0) {
		return ret;
	}
	fs_file_t_init(&source->file);
	ret = fs_open(&source->file, path, FS_O_READ);
	if (ret != 0) {
		media_volume_release(source->volume);
		source->volume = MEDIA_VOLUME_NONE;
		return ret;
	}
	source->file_open = true;
#else
	ARG_UNUSED(ret);
	return -ENOTSUP;
#endif
	return 0;
}

int video_file_close(struct video_file *source)
{
	int ret = 0;

	if (!source) {
		return -EINVAL;
	}
#if defined(CONFIG_FILE_SYSTEM)
	if (source->file_open) {
		ret = fs_close(&source->file);
		source->file_open = false;
	}
	if (source->volume != MEDIA_VOLUME_NONE) {
		media_volume_release(source->volume);
		source->volume = MEDIA_VOLUME_NONE;
	}
#endif
	return ret;
}
