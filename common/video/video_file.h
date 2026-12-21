/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared playback file handling.
 */

#ifndef VIDEO_FILE_H_
#define VIDEO_FILE_H_

#include <zephyr/fs/fs.h>

#include "media_volume.h"

struct video_file {
	struct fs_file_t file;
	bool file_open;
	enum media_volume_id volume;
};

/**
 * @brief Open a playback source on a persistently mounted volume.
 *
 * The `/SD:` FAT volume and, when enabled, the `/USB:` FAT/exFAT volume stay
 * mounted; `/USB:` is read-only and `/SD:` is read-only in USB host builds.
 * Opening a file pins the volume; closing releases it.
 *
 * @param[out] source File and volume reference owned by the active player.
 * @param[in] path Absolute source path.
 *
 * @retval 0 Source opened.
 * @retval -EINVAL Invalid argument or unsupported path prefix.
 * @retval -ENOTSUP The path selects a filesystem that is not built in.
 * @return Other negative mount or open error.
 */
int video_file_open(struct video_file *source, const char *path);

/**
 * @brief Close a playback source and release the volume reference.
 *
 * @param[in,out] source Active file and volume state.
 *
 * @retval 0 Source closed and volume reference released.
 * @retval -EINVAL Invalid argument.
 * @return Negative close error.
 */
int video_file_close(struct video_file *source);
#endif
