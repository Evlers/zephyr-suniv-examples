/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * One USB MSC LUN routes to the selected physical disk. The same disk uses
 * its native FAT mount point when owned by the application.
 */

#include <errno.h>

#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/disk_access.h>

#include <ff.h>

#include "reel_internal.h"

struct storage_medium {
	const char *disk;
	const char *name;
};

static const struct storage_medium media[] = {
	[REEL_USB_STORAGE_NOR] = { "NAND", "SPI NOR storage" },
	[REEL_USB_STORAGE_TF] = { "SD", "TF card" },
};

static FATFS fat_fs[ARRAY_SIZE(media)];
static struct fs_mount_t mounts[] = {
	[REEL_USB_STORAGE_NOR] = {
		.type = FS_FATFS, .mnt_point = "/NAND:", .fs_data = &fat_fs[REEL_USB_STORAGE_NOR],
		.flags = FS_MOUNT_FLAG_NO_FORMAT,
	},
	[REEL_USB_STORAGE_TF] = {
		.type = FS_FATFS, .mnt_point = "/SD:", .fs_data = &fat_fs[REEL_USB_STORAGE_TF],
		.flags = FS_MOUNT_FLAG_NO_FORMAT,
	},
};

K_MUTEX_DEFINE(storage_lock);
static enum reel_usb_storage_medium selected = IS_ENABLED(CONFIG_REEL_USB_STORAGE_MEDIA_TF) ?
						REEL_USB_STORAGE_TF : REEL_USB_STORAGE_NOR;
static bool mounted;
enum {
	HOST_DETACHED,
	HOST_ATTACHED,
	HOST_MEDIUM_REMOVED,
};
static atomic_t host_state;
static bool disk_acquired;
static bool sync_pending;
static uint64_t capacity_bytes;
static const char *status_reason = "not initialized";

static void storage_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(storage_work, storage_work_handler);

static bool has_host(void)
{
	return atomic_get(&host_state) != HOST_DETACHED;
}

static int sync_locked(void)
{
	int ret;

	if (!sync_pending) {
		return 0;
	}
	ret = disk_access_ioctl(media[selected].disk, DISK_IOCTL_CTRL_SYNC, NULL);
	if (ret == 0) {
		sync_pending = false;
	}
	return ret;
}

static int unmount_locked(void)
{
	int ret;

	if (!mounted) {
		return 0;
	}
	ret = fs_unmount(&mounts[selected]);
	if (ret == 0) {
		mounted = false;
	}
	return ret;
}

static int release_locked(void)
{
	int ret;

	if (!disk_acquired) {
		return 0;
	}
	ret = disk_access_ioctl(media[selected].disk, DISK_IOCTL_CTRL_DEINIT, NULL);
	if (ret == 0) {
		disk_acquired = false;
	}
	return ret;
}

static int refresh_locked(void)
{
	const char *disk = media[selected].disk;
	uint32_t sectors;
	uint32_t size;
	int ret;

	if (!disk_acquired) {
		ret = disk_access_init(disk);
		if (ret != 0) {
			capacity_bytes = 0;
			status_reason = "medium not ready";
			return ret;
		}
		disk_acquired = true;
	}

	if ((disk_access_status(disk) & DISK_STATUS_NOMEDIA) != 0) {
		if (disk_acquired) {
			(void)atomic_cas(&host_state, HOST_ATTACHED, HOST_MEDIUM_REMOVED);
		}
		if (unmount_locked() == 0) {
			(void)release_locked();
			/* The removed card already lost power. Never sync to its replacement. */
			sync_pending = false;
		}
		capacity_bytes = 0;
		status_reason = "medium not present";
		return -ENOMEDIUM;
	}
	if (atomic_get(&host_state) == HOST_MEDIUM_REMOVED) {
		return -ENOMEDIUM;
	}
	if (capacity_bytes != 0U) {
		return 0;
	}

	ret = disk_access_ioctl(disk, DISK_IOCTL_GET_SECTOR_COUNT, &sectors);
	if (ret == 0) {
		ret = disk_access_ioctl(disk, DISK_IOCTL_GET_SECTOR_SIZE, &size);
	}
	if (ret != 0 || size == 0U || sectors == 0U) {
		status_reason = "disk geometry unavailable";
		return ret != 0 ? ret : -EIO;
	}

	capacity_bytes = (uint64_t)sectors * size;
	status_reason = NULL;
	return 0;
}

static int mount_locked(void)
{
	struct fs_mount_t *mount = &mounts[selected];
	int ret;

	if (has_host()) {
		return -EBUSY;
	}
	ret = refresh_locked();
	if (ret != 0 || mounted) {
		return ret;
	}
	ret = sync_locked();
	if (ret != 0) {
		status_reason = "disk sync failed";
		return ret;
	}
	ret = fs_mount(mount);
	if (ret == 0) {
		mounted = true;
		status_reason = NULL;
	} else {
		if (ret == -ENODEV || ret == -EIO) {
			/* The mount reached FATFS and took its own disk reference. */
			(void)f_mount(NULL, mount->mnt_point + 1, 0);
			(void)disk_access_ioctl(media[selected].disk, DISK_IOCTL_CTRL_DEINIT, NULL);
		}
		status_reason = ret == -ENODEV ? "no FAT volume" : "FAT mount failed";
	}
	return ret;
}

int reel_usb_storage_select(enum reel_usb_storage_medium medium)
{
	int ret = 0;

	if ((unsigned int)medium >= ARRAY_SIZE(media)) {
		return -EINVAL;
	}
	k_mutex_lock(&storage_lock, K_FOREVER);

	if (has_host()) {
		ret = -EBUSY;
	} else if (selected != medium) {
		ret = sync_locked();
		if (ret == 0) {
			ret = unmount_locked();
		}
		if (ret == 0) {
			ret = release_locked();
		}
		if (ret == 0) {
			selected = medium;
			capacity_bytes = 0;
		}
	}
	if (ret == 0) {
		ret = mount_locked();
	}
	k_mutex_unlock(&storage_lock);
	return ret;
}

int reel_usb_storage_mount(void)
{
	int ret;

	k_mutex_lock(&storage_lock, K_FOREVER);
	ret = mount_locked();
	k_mutex_unlock(&storage_lock);
	return ret;
}

int reel_usb_storage_unmount(void)
{
	int ret;

	k_mutex_lock(&storage_lock, K_FOREVER);
	ret = unmount_locked();
	k_mutex_unlock(&storage_lock);
	return ret;
}

int reel_usb_storage_format(void)
{
#if IS_ENABLED(CONFIG_FS_FATFS_MKFS) && IS_ENABLED(CONFIG_FILE_SYSTEM_MKFS)
	int ret;

	k_mutex_lock(&storage_lock, K_FOREVER);
	if (has_host()) {
		ret = -EBUSY;
		goto out;
	}

	ret = unmount_locked();
	if (ret == 0) {
		ret = refresh_locked();
	}
	if (ret == 0) {
		ret = sync_locked();
	}
	if (ret == 0) {
		/* fs_mkfs initializes its own disk reference. */
		ret = fs_mkfs(FS_FATFS, (uintptr_t)(mounts[selected].mnt_point + 1), NULL, 0);
		(void)disk_access_ioctl(media[selected].disk, DISK_IOCTL_CTRL_DEINIT, NULL);
	}
	if (ret == 0) {
		ret = mount_locked();
	}
	if (ret != 0) {
		status_reason = "format failed";
	}
out:
	k_mutex_unlock(&storage_lock);
	return ret;
#else
	return -ENOTSUP;
#endif
}

void reel_usb_storage_host_attached(bool attached)
{
	bool changed = attached ? atomic_cas(&host_state, HOST_DETACHED, HOST_ATTACHED) :
				  atomic_set(&host_state, HOST_DETACHED) != HOST_DETACHED;

	if (changed) {
		(void)k_work_reschedule(&storage_work, attached ? K_NO_WAIT : K_MSEC(1000));
	}
}

void reel_usb_storage_get_info(struct reel_usb_storage_info *out)
{
	k_mutex_lock(&storage_lock, K_FOREVER);
	bool host = has_host() != 0;
	bool was_ready = capacity_bytes != 0U;
	int ret = refresh_locked();

	if (!host && !was_ready && ret == 0 && !mounted) {
		(void)mount_locked();
	}

	*out = (struct reel_usb_storage_info){
		.selected = selected,
		.media = media[selected].name,
		.ready = ret == 0,
		.mounted = mounted,
		.host = host,
		.capacity_bytes = capacity_bytes,
		.reason = host && ret == 0 && !mounted ? "exported to the USB host" : status_reason,
	};
	k_mutex_unlock(&storage_lock);
}

static void storage_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	k_mutex_lock(&storage_lock, K_FOREVER);
	if (has_host()) {
		(void)unmount_locked();
	} else {
		(void)mount_locked();
	}
	k_mutex_unlock(&storage_lock);
}

/*
 * MSC traffic and medium changes share the storage lock. Reject I/O until
 * local FAT is unmounted and while the USB configuration is inactive.
 */
static int host_disk_ready_locked(void)
{
	int ret;

	if (!has_host()) {
		return -ENOMEDIUM;
	}
	ret = unmount_locked();
	if (ret == 0) {
		ret = refresh_locked();
	}
	return ret;
}

static int msc_init(struct disk_info *disk)
{
	ARG_UNUSED(disk);
	return 0;
}

static int msc_status(struct disk_info *disk)
{
	int ret;

	ARG_UNUSED(disk);
	k_mutex_lock(&storage_lock, K_FOREVER);
	ret = host_disk_ready_locked();
	k_mutex_unlock(&storage_lock);
	return ret == 0 ? DISK_STATUS_OK : DISK_STATUS_NOMEDIA;
}

static int msc_read(struct disk_info *disk, uint8_t *buffer, uint32_t sector, uint32_t count)
{
	int ret;

	ARG_UNUSED(disk);
	k_mutex_lock(&storage_lock, K_FOREVER);
	ret = host_disk_ready_locked();
	if (ret == 0) {
		ret = disk_access_read(media[selected].disk, buffer, sector, count);
	}
	k_mutex_unlock(&storage_lock);
	return ret;
}

static int msc_write(struct disk_info *disk, const uint8_t *buffer, uint32_t sector, uint32_t count)
{
	int ret;

	ARG_UNUSED(disk);
	k_mutex_lock(&storage_lock, K_FOREVER);
	ret = host_disk_ready_locked();
	if (ret == 0) {
		sync_pending = true;
		ret = disk_access_write(media[selected].disk, buffer, sector, count);
	}
	k_mutex_unlock(&storage_lock);
	return ret;
}

static int msc_ioctl(struct disk_info *disk, uint8_t cmd, void *arg)
{
	int ret;

	ARG_UNUSED(disk);
	if (cmd == DISK_IOCTL_CTRL_INIT || cmd == DISK_IOCTL_CTRL_DEINIT) {
		return 0;
	}
	k_mutex_lock(&storage_lock, K_FOREVER);
	ret = host_disk_ready_locked();
	if (ret == 0) {
		ret = cmd == DISK_IOCTL_CTRL_SYNC ? sync_locked() :
		      disk_access_ioctl(media[selected].disk, cmd, arg);
	}
	k_mutex_unlock(&storage_lock);
	return ret;
}

static const struct disk_operations msc_ops = {
	.init = msc_init,
	.status = msc_status,
	.read = msc_read,
	.write = msc_write,
	.ioctl = msc_ioctl,
};

static struct disk_info msc_disk = {
	.name = REEL_USB_STORAGE_DISK,
	.ops = &msc_ops,
};

int reel_usb_storage_init(void)
{
	int ret = disk_access_register(&msc_disk);

	if (ret == 0) {
		(void)k_work_reschedule(&storage_work, K_MSEC(2000));
	}
	return ret;
}
