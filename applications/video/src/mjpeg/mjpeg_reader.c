/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MJPEG stream and file reader for the video application.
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

#include "mjpeg_prefetch.h"
#include "mjpeg_reader.h"
#include "mjpeg_streams.h"

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
static FATFS mjpeg_fatfs;
static struct fs_mount_t mjpeg_sd_mount = {
	.type = FS_FATFS,
	.mnt_point = "/SD:",
	.fs_data = &mjpeg_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static bool mjpeg_sd_mounted;
#endif

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM) && \
	defined(CONFIG_USBH_MSC_DISK)
static FATFS mjpeg_usb_fatfs;
static struct fs_mount_t mjpeg_usb_mount = {
	.type = FS_FATFS,
	.mnt_point = "/USB:",
	.fs_data = &mjpeg_usb_fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool mjpeg_usb_mounted;
#endif

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
static int mjpeg_mount_volume(struct fs_mount_t *mount, bool *mounted,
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
		/* FatFs registers the volume before attempting to read its
		 * boot sector. Undo the registration and the disk reference
		 * acquired by this attempt. A failure from fs_mount before the
		 * FatFs callback (-EBUSY) did not touch either.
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

static int mjpeg_volume_release(struct mjpeg_reader *reader)
{
	int ret = 0;

	if (reader->sd_volume) {
		int err = fs_unmount(&mjpeg_sd_mount);

		mjpeg_sd_mounted = err != 0;
		reader->sd_volume = false;
		if (ret == 0) {
			ret = err;
		}
	}
#if defined(CONFIG_USBH_MSC_DISK)
	if (reader->usb_volume) {
		int err = fs_unmount(&mjpeg_usb_mount);

		mjpeg_usb_mounted = err != 0;
		reader->usb_volume = false;
		if (ret == 0) {
			ret = err;
		}
	}
#endif
	return ret;
}
#endif /* CONFIG_FILE_SYSTEM && CONFIG_FAT_FILESYSTEM_ELM */

int mjpeg_reader_open(struct mjpeg_reader *reader,
		      const struct mjpeg_job *job,
		      struct mjpeg_stats *stats)
{
	memset(reader, 0, sizeof(*reader));
	reader->source = job->source;
	reader->stats = stats;

	if (job->source == MJ_SRC_EMBEDDED) {
		if (job->stream_index >= mjpeg_test_stream_count) {
			return -EINVAL;
		}
		reader->mem = mjpeg_test_streams[job->stream_index].data;
		reader->mem_size = mjpeg_test_streams[job->stream_index].size;
		reader->mem_pos = 0U;
		return 0;
	}

#if defined(CONFIG_FILE_SYSTEM)
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
	if (strncmp(job->path, "/SD:", 4U) == 0) {
		int ret = mjpeg_mount_volume(&mjpeg_sd_mount, &mjpeg_sd_mounted,
					     "SD:", "SD");

		if (ret != 0) {
			return ret;
		}
		reader->sd_volume = true;
	}
#endif
#if defined(CONFIG_USBH_MSC_DISK)
	if (strncmp(job->path, "/USB:", 5U) == 0) {
		int ret;

		/* Retry a failed detach before using another medium. */
		if (mjpeg_usb_mounted) {
			ret = fs_unmount(&mjpeg_usb_mount);
			if (ret != 0) {
				return ret;
			}
			mjpeg_usb_mounted = false;
		}
		if (!usbh_msc_ready()) {
			return -ENODEV;
		}
		ret = mjpeg_mount_volume(&mjpeg_usb_mount, &mjpeg_usb_mounted,
					 "USB:", "USB");
		if (ret != 0) {
			return ret;
		}
		reader->usb_volume = true;
	}
#endif
	fs_file_t_init(&reader->file);
	{
		int ret = fs_open(&reader->file, job->path, FS_O_READ);

		if (ret != 0) {
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
			(void)mjpeg_volume_release(reader);
#endif
			return ret;
		}
	}
	reader->file_open = true;
	mjpeg_prefetch_start(&reader->file);
	return 0;
#else
	return -ENOTSUP;
#endif
}

int mjpeg_reader_read(struct mjpeg_reader *reader, uint8_t *dst,
		      size_t max_len)
{
	if (max_len == 0U) {
		return 0;
	}
	if (reader->source == MJ_SRC_EMBEDDED) {
		size_t n = reader->mem_size - reader->mem_pos;

		if (n > max_len) {
			n = max_len;
		}
		if (n > 0U) {
			memcpy(dst, reader->mem + reader->mem_pos, n);
			reader->mem_pos += n;
		}
		return (int)n;
	}
#if defined(CONFIG_FILE_SYSTEM)
	if (!reader->file_open) {
		return -EBADF;
	}
	{
		uint32_t read_us;
		int ret = mjpeg_prefetch_read(dst, max_len, &read_us);

		mjpeg_stats_add_read(reader->stats,
				     ret > 0 ? (uint64_t)ret : 0U,
				     read_us == UINT32_MAX ? 0U : read_us,
				     read_us != UINT32_MAX);
		if (ret < 0) {
			return (int)ret;
		}
		return (int)ret;
	}
#else
	return -ENOTSUP;
#endif
}

int mjpeg_reader_rewind(struct mjpeg_reader *reader)
{
	if (reader->source == MJ_SRC_EMBEDDED) {
		reader->mem_pos = 0U;
		return 0;
	}
#if defined(CONFIG_FILE_SYSTEM)
	if (!reader->file_open) {
		return -EBADF;
	}
	{
		int ret;

		mjpeg_prefetch_stop();
		ret = fs_seek(&reader->file, 0, FS_SEEK_SET);
		if (ret == 0) {
			mjpeg_prefetch_start(&reader->file);
		}
		return ret;
	}
#else
	return -ENOTSUP;
#endif
}

int mjpeg_reader_close(struct mjpeg_reader *reader)
{
	int ret = 0;

#if defined(CONFIG_FILE_SYSTEM)
	if (reader->file_open) {
		mjpeg_prefetch_stop();
		ret = fs_close(&reader->file);
		reader->file_open = false;
	}
#if defined(CONFIG_FAT_FILESYSTEM_ELM)
	{
		int err = mjpeg_volume_release(reader);

		if (ret == 0) {
			ret = err;
		}
	}
#endif
#endif
	return ret;
}
