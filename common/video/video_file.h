/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared read-only playback file handling.
 */

#ifndef VIDEO_FILE_H_
#define VIDEO_FILE_H_

#include <zephyr/fs/fs.h>

struct video_file {
	struct fs_file_t file;
	bool file_open;
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
	bool sd_volume;
#endif
#if defined(CONFIG_USBH_MSC_DISK)
	bool usb_volume;
#endif
};

/**
 * @brief Mount the requested volume and open a playback source read-only.
 *
 * @param[out] source File and mount state owned by the active player.
 * @param[in] path Absolute source path.
 *
 * @return Zero or a negative mount or open error.
 */
int video_file_open(struct video_file *source, const char *path);

/**
 * @brief Close a playback source and release any volume mounted for it.
 *
 * @param[in,out] source Active file and mount state.
 *
 * @return Zero or the first negative close or unmount error.
 */
int video_file_close(struct video_file *source);
#endif
