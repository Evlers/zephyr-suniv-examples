/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * FAT volume mount lifecycle for the music application.
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_FILE_SYSTEM)
#include <zephyr/fs/fs.h>
#include <zephyr/storage/disk_access.h>
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
#include <ff.h>
#endif
#endif
#if defined(CONFIG_USBH_MSC_DISK)
#include <zephyr/usb/class/usbh_msc.h>
#endif

#include "medium.h"

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
#define MUSIC_HAS_FATFS 1
#else
#define MUSIC_HAS_FATFS 0
#endif

#if MUSIC_HAS_FATFS
static FATFS music_sd_fatfs;
static struct fs_mount_t music_sd_mount = {
	.type = FS_FATFS,
	.mnt_point = "/SD:",
	.fs_data = &music_sd_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static bool music_sd_mounted;
#endif

#if MUSIC_HAS_FATFS && defined(CONFIG_USBH_MSC_DISK)
static FATFS music_usb_fatfs;
static struct fs_mount_t music_usb_mount = {
	.type = FS_FATFS,
	.mnt_point = "/USB:",
	.fs_data = &music_usb_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool music_usb_mounted;
#endif

#if MUSIC_HAS_FATFS && DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
static FATFS music_ddr_fatfs;
static struct fs_mount_t music_ddr_mount = {
	.type = FS_FATFS,
	.mnt_point = "/DDR:",
	.fs_data = &music_ddr_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool music_ddr_mounted;
#endif

#if MUSIC_HAS_FATFS
static int volume_prepare(struct fs_mount_t *mount, bool *mounted,
			  const char *volume, const char *disk)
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
		/* FatFs registers the volume before reading its boot sector;
		 * undo the registration and the disk reference acquired by
		 * this attempt. -EBUSY means another owner already holds the
		 * mount, so that state must not be cleared here.
		 */
		if (ret != -EBUSY) {
			(void)f_mount(NULL, volume, 0);
			(void)disk_access_ioctl(disk, DISK_IOCTL_CTRL_DEINIT,
						NULL);
		}
		return ret;
	}
	*mounted = true;
	return 0;
}

static int volume_release(struct fs_mount_t *mount, bool *mounted)
{
	int ret;

	if (!*mounted) {
		return 0;
	}
	ret = fs_unmount(mount);
	*mounted = ret != 0;
	return ret;
}
#endif /* MUSIC_HAS_FATFS */

int music_medium_prepare(const char *path, enum music_medium_id *medium)
{
	*medium = MUSIC_MEDIUM_NONE;

#if !MUSIC_HAS_FATFS
	ARG_UNUSED(path);
	return -ENOTSUP;
#else
	if (strncmp(path, "/SD:", 4U) == 0) {
		int ret = volume_prepare(&music_sd_mount, &music_sd_mounted,
					 "SD:", "SD");

		if (ret != 0) {
			return ret;
		}
		*medium = MUSIC_MEDIUM_SD;
		return 0;
	}
#if defined(CONFIG_USBH_MSC_DISK)
	if (strncmp(path, "/USB:", 5U) == 0) {
		int ret;

		/* Retry a failed detach before checking the device again. */
		if (music_usb_mounted) {
			ret = fs_unmount(&music_usb_mount);
			if (ret != 0) {
				return ret;
			}
			music_usb_mounted = false;
		}
		if (!usbh_msc_ready()) {
			return -ENODEV;
		}
		ret = volume_prepare(&music_usb_mount, &music_usb_mounted,
				     "USB:", "USB");
		if (ret != 0) {
			return ret;
		}
		*medium = MUSIC_MEDIUM_USB;
		return 0;
	}
#endif
#if DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
	if (strncmp(path, "/DDR:", 5U) == 0) {
		int ret = volume_prepare(&music_ddr_mount, &music_ddr_mounted,
					 "DDR:", "DDR");

		if (ret != 0) {
			return ret;
		}
		*medium = MUSIC_MEDIUM_DDR;
		return 0;
	}
#endif
	return -EINVAL;
#endif /* MUSIC_HAS_FATFS */
}

int music_medium_release(enum music_medium_id medium)
{
#if !MUSIC_HAS_FATFS
	ARG_UNUSED(medium);
	return 0;
#else
	switch (medium) {
	case MUSIC_MEDIUM_SD:
		return volume_release(&music_sd_mount, &music_sd_mounted);
#if defined(CONFIG_USBH_MSC_DISK)
	case MUSIC_MEDIUM_USB:
		return volume_release(&music_usb_mount, &music_usb_mounted);
#endif
#if DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
	case MUSIC_MEDIUM_DDR:
		return volume_release(&music_ddr_mount, &music_ddr_mounted);
#endif
	case MUSIC_MEDIUM_NONE:
	default:
		return 0;
	}
#endif
}
