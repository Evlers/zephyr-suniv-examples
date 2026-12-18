/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * FAT volume mount lifecycle for the audio application.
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
#define AUDIO_HAS_FATFS 1
#else
#define AUDIO_HAS_FATFS 0
#endif

#if AUDIO_HAS_FATFS
static FATFS audio_sd_fatfs;
static struct fs_mount_t audio_sd_mount = {
	.type = FS_FATFS,
	.mnt_point = "/SD:",
	.fs_data = &audio_sd_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static bool audio_sd_mounted;
#endif

#if AUDIO_HAS_FATFS && defined(CONFIG_USBH_MSC_DISK)
static FATFS audio_usb_fatfs;
static struct fs_mount_t audio_usb_mount = {
	.type = FS_FATFS,
	.mnt_point = "/USB:",
	.fs_data = &audio_usb_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool audio_usb_mounted;
#endif

#if AUDIO_HAS_FATFS && DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
static FATFS audio_ddr_fatfs;
static struct fs_mount_t audio_ddr_mount = {
	.type = FS_FATFS,
	.mnt_point = "/DDR:",
	.fs_data = &audio_ddr_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool audio_ddr_mounted;
#endif

#if AUDIO_HAS_FATFS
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
#endif /* AUDIO_HAS_FATFS */

int audio_medium_prepare(const char *path, enum audio_medium_id *medium)
{
	*medium = AUDIO_MEDIUM_NONE;

#if !AUDIO_HAS_FATFS
	ARG_UNUSED(path);
	return -ENOTSUP;
#else
	if (strncmp(path, "/SD:", 4U) == 0) {
		int ret = volume_prepare(&audio_sd_mount, &audio_sd_mounted,
					 "SD:", "SD");

		if (ret != 0) {
			return ret;
		}
		*medium = AUDIO_MEDIUM_SD;
		return 0;
	}
#if defined(CONFIG_USBH_MSC_DISK)
	if (strncmp(path, "/USB:", 5U) == 0) {
		int ret;

		/* Retry a failed detach before checking the device again. */
		if (audio_usb_mounted) {
			ret = fs_unmount(&audio_usb_mount);
			if (ret != 0) {
				return ret;
			}
			audio_usb_mounted = false;
		}
		if (!usbh_msc_ready()) {
			return -ENODEV;
		}
		ret = volume_prepare(&audio_usb_mount, &audio_usb_mounted,
				     "USB:", "USB");
		if (ret != 0) {
			return ret;
		}
		*medium = AUDIO_MEDIUM_USB;
		return 0;
	}
#endif
#if DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
	if (strncmp(path, "/DDR:", 5U) == 0) {
		int ret = volume_prepare(&audio_ddr_mount, &audio_ddr_mounted,
					 "DDR:", "DDR");

		if (ret != 0) {
			return ret;
		}
		*medium = AUDIO_MEDIUM_DDR;
		return 0;
	}
#endif
	return -EINVAL;
#endif /* AUDIO_HAS_FATFS */
}

int audio_medium_release(enum audio_medium_id medium)
{
#if !AUDIO_HAS_FATFS
	ARG_UNUSED(medium);
	return 0;
#else
	switch (medium) {
	case AUDIO_MEDIUM_SD:
		return volume_release(&audio_sd_mount, &audio_sd_mounted);
#if defined(CONFIG_USBH_MSC_DISK)
	case AUDIO_MEDIUM_USB:
		return volume_release(&audio_usb_mount, &audio_usb_mounted);
#endif
#if DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) && \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
	case AUDIO_MEDIUM_DDR:
		return volume_release(&audio_ddr_mount, &audio_ddr_mounted);
#endif
	case AUDIO_MEDIUM_NONE:
	default:
		return 0;
	}
#endif
}
