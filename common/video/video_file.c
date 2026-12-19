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
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
#include <ff.h>
#include <zephyr/storage/disk_access.h>
#endif
#endif
#if defined(CONFIG_USBH_MSC_DISK)
#include <zephyr/usb/class/usbh_msc.h>
#endif

#include "video_file.h"

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
static FATFS video_fatfs;
static struct fs_mount_t video_sd_mount = {
	.type = FS_FATFS,
	.mnt_point = "/SD:",
	.fs_data = &video_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static bool video_sd_mounted;
#endif

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM) &&                           \
	defined(CONFIG_USBH_MSC_DISK)
static FATFS video_usb_fatfs;
static struct fs_mount_t video_usb_mount = {
	.type = FS_FATFS,
	.mnt_point = "/USB:",
	.fs_data = &video_usb_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool video_usb_mounted;
#endif

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
static int video_mount_volume(struct fs_mount_t *mount, bool *mounted, const char *volume,
			      const char *disk)
{
	int ret;

	/* Retry a failed detach before using the volume again. */
	if (*mounted) {
		ret = fs_unmount(mount);
		if (ret != 0) {
			return ret;
		}
		*mounted = false;
	}

	ret = fs_mount(mount);
	if (ret != 0) {
		/* FatFs registers the volume before attempting to read its
		 * boot sector. Undo the registration and the disk reference
		 * acquired by this attempt. A failure from fs_mount before the
		 * FatFs callback (-EBUSY) did not touch either.
		 */
		if (ret != -EBUSY) {
			(void)f_mount(NULL, volume, 0);
			(void)disk_access_ioctl(disk, DISK_IOCTL_CTRL_DEINIT, NULL);
		}
		return ret;
	}
	*mounted = true;
	return 0;
}

static int video_volume_release(struct video_file *source)
{
	int ret = 0;

	if (source->sd_volume) {
		int err = fs_unmount(&video_sd_mount);

		video_sd_mounted = err != 0;
		source->sd_volume = false;
		if (ret == 0) {
			ret = err;
		}
	}
#if defined(CONFIG_USBH_MSC_DISK)
	if (source->usb_volume) {
		int err = fs_unmount(&video_usb_mount);

		video_usb_mounted = err != 0;
		source->usb_volume = false;
		if (ret == 0) {
			ret = err;
		}
	}
#endif
	return ret;
}
#endif /* CONFIG_FILE_SYSTEM && CONFIG_FAT_FILESYSTEM_ELM */

int video_file_open(struct video_file *source, const char *path)
{
	memset(source, 0, sizeof(*source));
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
	if (strncmp(path, "/SD:", 4U) == 0) {
		int ret = video_mount_volume(&video_sd_mount, &video_sd_mounted, "SD:", "SD");

		if (ret != 0) {
			return ret;
		}
		source->sd_volume = true;
	}
#endif
#if defined(CONFIG_USBH_MSC_DISK)
	if (strncmp(path, "/USB:", 5U) == 0) {
		int ret;

		/* Retry a failed detach before using another medium. */
		if (video_usb_mounted) {
			ret = fs_unmount(&video_usb_mount);
			if (ret != 0) {
				return ret;
			}
			video_usb_mounted = false;
		}
		if (!usbh_msc_ready()) {
			return -ENODEV;
		}
		ret = video_mount_volume(&video_usb_mount, &video_usb_mounted, "USB:", "USB");
		if (ret != 0) {
			return ret;
		}
		source->usb_volume = true;
	}
#endif
	fs_file_t_init(&source->file);
	{
		int ret = fs_open(&source->file, path, FS_O_READ);

		if (ret != 0) {
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
			(void)video_volume_release(source);
#endif
			return ret;
		}
	}
	source->file_open = true;
	return 0;
}

int video_file_close(struct video_file *source)
{
	int ret = 0;

#if defined(CONFIG_FILE_SYSTEM)
	if (source->file_open) {
		ret = fs_close(&source->file);
		source->file_open = false;
	}
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
	{
		int err = video_volume_release(source);

		if (ret == 0) {
			ret = err;
		}
	}
#endif
#endif
	return ret;
}
