/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MangoPi R3 USB host mass storage (U disk) example.
 *
 * The suniv MUSB controller is switched to the A-device (host) role and the
 * Zephyr USB host stack enumerates a USB flash drive connected to the OTG
 * connector J2. The USBH_MSC_DISK bridge exposes the drive as disk "USB" and
 * the ELM FatFs stack mounts it read-only; shell commands list directories
 * and print file CRC32 values.
 *
 * Everything is read-only: the MSC class only implements TEST UNIT READY,
 * INQUIRY, READ CAPACITY(10) and READ(10), the disk bridge rejects writes
 * with -EROFS and FatFs is built for read-only operation. No disk is
 * formatted and no data is written to the USB drive.
 *
 * Board power: the J2 VBUS pin is tied to VCCIN on the MangoPi R3, so the
 * board must be powered from the console USB port (J3) or a 5 V input while
 * the U disk is attached to J2. Verify 5 V on J2 VBUS before plugging a drive.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/class/usbh_msc.h>
#include <zephyr/usb/usbh.h>

#include <ff.h>

LOG_MODULE_REGISTER(usb_host_msc_sample, LOG_LEVEL_INF);

#define USB_DISK_NAME		"USB"
#define USB_MOUNT_POINT		"/USB:"
#define USB_PATH_MAX		256U
#define USB_SECTOR_SIZE		512U
#define CAT_BUF_SIZE		4096U

USBH_CONTROLLER_DEFINE(uhs_ctx, DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0)));

static FATFS fatfs;
static uint8_t cat_buf[CAT_BUF_SIZE];
static struct fs_mount_t usb_mount = {
	.type = FS_FATFS,
	.mnt_point = USB_MOUNT_POINT,
	.fs_data = &fatfs,
	.flags = FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool host_enabled;
static bool mounted;
static uint32_t mounted_media_id;
static uint8_t fat_sector_buf[USB_SECTOR_SIZE] __aligned(4);
static uint32_t fat_sector_lba;
static bool fat_sector_valid;

static unsigned int fat_type_number(void)
{
	switch (fatfs.fs_type) {
	case FS_FAT12:
		return 12U;
	case FS_FAT16:
		return 16U;
	case FS_FAT32:
		return 32U;
	default:
		return 0U;
	}
}

static void fat_cache_invalidate(void)
{
	fat_sector_valid = false;
}

static int fat_sector_load(uint32_t lba)
{
	int ret;

	if (fat_sector_valid && fat_sector_lba == lba) {
		return 0;
	}

	ret = disk_access_read(USB_DISK_NAME, fat_sector_buf, lba, 1U);
	if (ret != 0) {
		fat_sector_valid = false;
		return ret;
	}

	fat_sector_lba = lba;
	fat_sector_valid = true;
	return 0;
}

static int fat_read_bytes(uint64_t offset, uint8_t *dst, size_t len)
{
	uint64_t fat_bytes = (uint64_t)fatfs.fsize * USB_SECTOR_SIZE;

	if (offset > fat_bytes || len > fat_bytes - offset) {
		return -EIO;
	}

	while (len > 0U) {
		uint64_t sector_index = offset / USB_SECTOR_SIZE;
		uint64_t sector = (uint64_t)fatfs.fatbase + sector_index;
		size_t pos = (size_t)(offset % USB_SECTOR_SIZE);
		size_t chunk = MIN(len, USB_SECTOR_SIZE - pos);
		int ret;

		if (sector > UINT32_MAX) {
			return -EIO;
		}
		ret = fat_sector_load((uint32_t)sector);
		if (ret != 0) {
			return ret;
		}
		memcpy(dst, &fat_sector_buf[pos], chunk);
		dst += chunk;
		offset += chunk;
		len -= chunk;
	}

	return 0;
}

static int fat_next_cluster(uint32_t cluster, uint32_t *next, bool *eoc)
{
	uint8_t raw[4];
	uint32_t value;
	int ret;

	if (cluster < 2U || cluster >= fatfs.n_fatent) {
		return -EIO;
	}

	switch (fatfs.fs_type) {
	case FS_FAT12:
		ret = fat_read_bytes((uint64_t)cluster + cluster / 2U, raw, 2U);
		if (ret != 0) {
			return ret;
		}
		value = sys_get_le16(raw);
		if ((cluster & 1U) != 0U) {
			value >>= 4U;
		}
		value &= 0x0FFFU;
		if (value == 0x0FF7U) {
			return -EIO;
		}
		if (value >= 0x0FF8U) {
			*eoc = true;
			return 0;
		}
		break;
	case FS_FAT16:
		ret = fat_read_bytes((uint64_t)cluster * 2U, raw, 2U);
		if (ret != 0) {
			return ret;
		}
		value = sys_get_le16(raw);
		if (value == 0xFFF7U) {
			return -EIO;
		}
		if (value >= 0xFFF8U) {
			*eoc = true;
			return 0;
		}
		break;
	case FS_FAT32:
		ret = fat_read_bytes((uint64_t)cluster * 4U, raw, 4U);
		if (ret != 0) {
			return ret;
		}
		value = sys_get_le32(raw) & 0x0FFFFFFFU;
		if (value == 0x0FFFFFF7U) {
			return -EIO;
		}
		if (value >= 0x0FFFFFF8U) {
			*eoc = true;
			return 0;
		}
		break;
	default:
		return -ENOTSUP;
	}

	if (value < 2U || value >= fatfs.n_fatent) {
		return -EIO;
	}
	*next = value;
	*eoc = false;
	return 0;
}

/*
 * Validate the FAT12/16/32 cluster chain of an open file against its size.
 * FatFs stops reading at the declared file size, so a cyclic or premature
 * chain can otherwise still produce a complete, successful content CRC.
 */
static int validate_file_chain(const struct fs_file_t *file, size_t size)
{
	const FIL *fp = file->filep;
	uint64_t cluster_bytes;
	uint64_t needed;
	uint32_t cluster;
	uint32_t tortoise;
	uint32_t power = 1U;
	uint32_t lam = 0U;
	int result = 0;

	if (fatfs.fs_type != FS_FAT12 && fatfs.fs_type != FS_FAT16 &&
	    fatfs.fs_type != FS_FAT32) {
		return 0;
	}
	if (size == 0U) {
		return 0;
	}
	if (fp == NULL || fatfs.csize == 0U) {
		return -EIO;
	}

	/* Keep validation's FAT reads local to this call. */
	fat_cache_invalidate();

	cluster_bytes = (uint64_t)fatfs.csize * USB_SECTOR_SIZE;
	needed = ((uint64_t)size + cluster_bytes - 1U) / cluster_bytes;
	cluster = (uint32_t)fp->obj.sclust;
	if (cluster < 2U || cluster >= fatfs.n_fatent) {
		result = -EIO;
		goto out;
	}

	tortoise = cluster;
	for (uint64_t i = 0U; i < needed; i++) {
		uint32_t next = 0U;
		bool eoc = false;
		int ret = fat_next_cluster(cluster, &next, &eoc);

		if (ret != 0) {
			result = ret;
			goto out;
		}
		if (i + 1U < needed) {
			if (eoc) {
				result = -EIO;
				goto out;
			}
			cluster = next;
			lam++;
			if (cluster == tortoise) {
				result = -EIO;
				goto out;
			}
			if (lam == power) {
				tortoise = cluster;
				power = power > UINT32_MAX / 2U ?
					UINT32_MAX : power << 1U;
				lam = 0U;
			}
		} else if (!eoc) {
			/* Extra cluster or a cycle at the declared end. */
			result = -EIO;
			goto out;
		}
	}

out:
	fat_cache_invalidate();
	return result;
}

/*
 * Always clear the tracked media ID first so an unmount failure cannot leave
 * the old geometry reusable; the next command retries fs_unmount().
 */
static int release_mount(void)
{
	int ret = 0;

	fat_cache_invalidate();
	if (!mounted) {
		mounted_media_id = 0U;
		return 0;
	}

	mounted_media_id = 0U;
	ret = fs_unmount(&usb_mount);
	if (ret == 0) {
		mounted = false;
	}

	return ret;
}

static int get_attachment_media_id(uint32_t *media_id)
{
	struct usbh_msc_info info;
	int ret;

	if (!host_enabled || !usbh_msc_ready()) {
		return -ENODEV;
	}

	ret = usbh_msc_get_info(&info);
	if (ret != 0) {
		return ret;
	}
	if (info.media_id == 0U) {
		return -ENODEV;
	}

	*media_id = info.media_id;
	return 0;
}

static int check_mounted_attachment(void)
{
	uint32_t media_id;
	int ret = get_attachment_media_id(&media_id);

	if (ret != 0) {
		(void)release_mount();
		return ret;
	}
	if (!mounted || mounted_media_id != media_id) {
		(void)release_mount();
		return -ENODEV;
	}

	return 0;
}

static int mount_volume(uint32_t media_id)
{
	uint32_t current_id;
	int ret;

	if (!host_enabled || !usbh_msc_ready()) {
		return -ENODEV;
	}

	ret = get_attachment_media_id(&current_id);
	if (ret != 0) {
		return ret;
	}
	if (current_id != media_id) {
		return -ENODEV;
	}

	fat_cache_invalidate();
	ret = fs_mount(&usb_mount);
	if (ret != 0) {
		/* FatFs registers the volume before reading its boot sector;
		 * undo initialization on a bad volume. -EBUSY means another
		 * mount owns the slot and must not be cleared here.
		 */
		if (ret != -EBUSY) {
			(void)f_mount(NULL, USB_DISK_NAME ":", 0);
			(void)disk_access_ioctl(USB_DISK_NAME,
						DISK_IOCTL_CTRL_DEINIT, NULL);
		}
		return ret;
	}

	mounted = true;
	mounted_media_id = media_id;

	/* The drive may have changed while fs_mount() was probing it. */
	ret = get_attachment_media_id(&current_id);
	if (ret != 0 || current_id != media_id) {
		(void)release_mount();
		return ret != 0 ? ret : -ENODEV;
	}

	return 0;
}

static int ensure_mounted(void)
{
	struct usbh_msc_info info;
	int ret;

	if (!host_enabled) {
		(void)release_mount();
		return -ENODEV;
	}

	ret = usbh_msc_get_info(&info);
	if (ret != 0) {
		(void)release_mount();
		return ret;
	}

	if (mounted && mounted_media_id != info.media_id) {
		ret = release_mount();
		if (ret != 0) {
			return ret;
		}
	}

	if (mounted) {
		return 0;
	}

	return mount_volume(info.media_id);
}

static int make_full_path(const char *path, char *full, size_t full_len)
{
	int n;

	if (path == NULL || path[0] == '\0') {
		path = "/";
	}

	if (path[0] != '/') {
		n = snprintf(full, full_len, USB_MOUNT_POINT "/%s", path);
	} else if (path[1] == '\0') {
		n = snprintf(full, full_len, "%s", USB_MOUNT_POINT);
	} else {
		n = snprintf(full, full_len, "%s%s", USB_MOUNT_POINT, path);
	}

	if (n < 0 || (size_t)n >= full_len) {
		return -ENAMETOOLONG;
	}

	return 0;
}

static int finish_command(int ret, const char *what, const char *arg,
			  const struct shell *sh)
{
	struct usbh_msc_info info = { 0 };
	bool stale = !usbh_msc_ready() ||
		     usbh_msc_get_info(&info) != 0 ||
		     (mounted && mounted_media_id != info.media_id);

	if (stale || ret == -ENODEV || ret == -EIO) {
		int release_ret = release_mount();

		if (ret == 0 && stale) {
			ret = -ENODEV;
		} else if (ret == 0 && release_ret != 0) {
			ret = release_ret;
		}
	}

	if (ret != 0) {
		shell_error(sh, "%s %s: %d", what, arg, ret);
	}

	return ret;
}

static int cmd_umsc_info(const struct shell *sh, size_t argc, char **argv)
{
	struct usbh_msc_info info;
	uint64_t total_bytes;
	uint64_t kib;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = usbh_msc_get_info(&info);
	if (ret != 0) {
		(void)release_mount();
		shell_error(sh, "no mass storage device: %d", ret);
		return ret;
	}

	if (mounted && mounted_media_id != info.media_id) {
		(void)release_mount();
	}

	shell_print(sh, "vendor : %.8s", info.vendor);
	shell_print(sh, "product: %.16s", info.product);
	shell_print(sh, "revision: %.4s", info.revision);
	total_bytes = (uint64_t)info.block_count * info.block_size;
	kib = total_bytes / 1024U;
	shell_print(sh, "capacity: %u blocks x %u bytes = %llu KiB",
		    info.block_count, info.block_size,
		    (unsigned long long)kib);

	if (mounted && mounted_media_id == info.media_id) {
		shell_print(sh, "filesystem: FAT%u, %u-byte clusters",
			    fat_type_number(),
			    (uint32_t)fatfs.csize * USB_SECTOR_SIZE);
	} else {
		shell_print(sh, "filesystem: not mounted (run: umsc mount)");
	}

	return 0;
}

static int cmd_umsc_mount(const struct shell *sh, size_t argc, char **argv)
{
	struct usbh_msc_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!host_enabled) {
		(void)release_mount();
		shell_error(sh, "USB host is not enabled");
		return -ENODEV;
	}

	if (!usbh_msc_ready() || usbh_msc_get_info(&info) != 0) {
		(void)release_mount();
		shell_error(sh, "no mass storage device");
		return -ENODEV;
	}

	ret = release_mount();
	if (ret != 0) {
		shell_error(sh, "FAT unmount failed: %d", ret);
		return ret;
	}

	ret = mount_volume(info.media_id);
	if (ret != 0) {
		shell_error(sh, "FAT mount failed: %d", ret);
		return ret;
	}

	ret = check_mounted_attachment();
	if (ret != 0) {
		shell_error(sh, "FAT mount failed: %d", ret);
		return ret;
	}

	shell_print(sh, "mounted FAT%u volume", fat_type_number());

	return 0;
}

static int cmd_umsc_ls(const struct shell *sh, size_t argc, char **argv)
{
	const char *path = (argc > 1) ? argv[1] : "/";
	char full[USB_PATH_MAX];
	struct fs_dir_t dir;
	int ret = ensure_mounted();

	if (ret != 0) {
		shell_error(sh, "no mounted filesystem: %d", ret);
		return ret;
	}

	ret = make_full_path(path, full, sizeof(full));
	if (ret != 0) {
		return finish_command(ret, "ls", path, sh);
	}

	fs_dir_t_init(&dir);
	ret = fs_opendir(&dir, full);
	if (ret == 0) {
		shell_print(sh, "directory %s:",
			    (path == NULL || path[0] == '\0') ? "/" : path);

		for (;;) {
			struct fs_dirent entry;

			ret = fs_readdir(&dir, &entry);
			if (ret != 0) {
				break;
			}
			if (entry.name[0] == '\0') {
				ret = 0;
				break;
			}
			shell_print(sh, "%c %8u  %s",
				    entry.type == FS_DIR_ENTRY_DIR ? 'D' : 'F',
				    (uint32_t)entry.size, entry.name);
		}

		int close_ret = fs_closedir(&dir);

		if (ret == 0 && close_ret != 0) {
			ret = close_ret;
		}
	}

	return finish_command(ret, "ls", path, sh);
}

static int cmd_umsc_cat(const struct shell *sh, size_t argc, char **argv)
{
	char full[USB_PATH_MAX];
	struct fs_dirent stat;
	struct fs_file_t file;
	uint8_t first[32];
	size_t first_len = 0U;
	uint32_t total = 0U;
	uint32_t crc = 0U;
	int ret;

	if (argc < 2) {
		return -EINVAL;
	}

	ret = ensure_mounted();
	if (ret != 0) {
		shell_error(sh, "no mounted filesystem: %d", ret);
		return ret;
	}

	if (argv[1][0] == '\0' || strcmp(argv[1], "/") == 0) {
		return finish_command(-EISDIR, "cat", argv[1], sh);
	}

	ret = make_full_path(argv[1], full, sizeof(full));
	if (ret != 0) {
		return finish_command(ret, "cat", argv[1], sh);
	}

	ret = fs_stat(full, &stat);
	if (ret == 0) {
		if (stat.type == FS_DIR_ENTRY_DIR) {
			ret = -EISDIR;
		} else if (stat.size == 0U) {
			ret = check_mounted_attachment();
			if (ret != 0) {
				return finish_command(ret, "cat", argv[1], sh);
			}
			shell_print(sh, "%s: empty file", argv[1]);
			return finish_command(0, "cat", argv[1], sh);
		}
	}
	if (ret != 0) {
		return finish_command(ret, "cat", argv[1], sh);
	}

	fs_file_t_init(&file);
	ret = fs_open(&file, full, FS_O_READ);
	if (ret != 0) {
		return finish_command(ret, "cat", argv[1], sh);
	}

	ret = validate_file_chain(&file, stat.size);
	if (ret == 0) {
		for (;;) {
			ssize_t n = fs_read(&file, cat_buf, sizeof(cat_buf));

			if (n < 0) {
				ret = (int)n;
				break;
			}
			if (n == 0) {
				ret = 0;
				break;
			}

			crc = crc32_ieee_update(crc, cat_buf, (size_t)n);
			for (size_t i = 0U;
			     i < (size_t)n && first_len < sizeof(first); i++) {
				first[first_len++] = cat_buf[i];
			}

			if (total > UINT32_MAX - (uint32_t)n) {
				ret = -EIO;
				break;
			}
			total += (uint32_t)n;
		}
	}

	int close_ret = fs_close(&file);

	if (ret == 0 && close_ret != 0) {
		ret = close_ret;
	}
	if (ret == 0 && (uint64_t)total != (uint64_t)stat.size) {
		ret = -EIO;
	}
	if (ret != 0) {
		return finish_command(ret, "cat", argv[1], sh);
	}

	ret = check_mounted_attachment();
	if (ret != 0) {
		return finish_command(ret, "cat", argv[1], sh);
	}

	shell_print(sh, "%s: %u bytes read, CRC32 %08x", argv[1], total, crc);

	if (first_len > 0U) {
		char line[16U * 3U + 1U];
		size_t shown = MIN(first_len, 16U);

		for (size_t i = 0U; i < shown; i++) {
			snprintk(&line[i * 3U], sizeof(line) - i * 3U, "%02x ",
				 first[i]);
		}

		shell_print(sh, "first %u bytes: %s", shown, line);
	}

	return finish_command(0, "cat", argv[1], sh);
}

static int cmd_umsc_reset(const struct shell *sh, size_t argc, char **argv)
{
	int ret;
	int unmount_ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = usbh_msc_bot_reset();
	unmount_ret = release_mount();
	if (ret != 0) {
		shell_error(sh, "BOT reset failed: %d", ret);
		return ret;
	}
	if (unmount_ret != 0) {
		shell_error(sh, "FAT unmount failed: %d", unmount_ret);
		return unmount_ret;
	}

	shell_print(sh, "BOT reset done");

	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(umsc_cmds,
	SHELL_CMD(info, NULL, "Show device capacity and filesystem", cmd_umsc_info),
	SHELL_CMD(mount, NULL, "Mount the FAT volume", cmd_umsc_mount),
	SHELL_CMD_ARG(ls, NULL, "List a directory: ls [path]", cmd_umsc_ls, 1, 1),
	SHELL_CMD_ARG(cat, NULL, "Read a file and print CRC32: cat <path>",
		      cmd_umsc_cat, 2, 0),
	SHELL_CMD(reset, NULL, "Reset the BOT transport", cmd_umsc_reset),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(umsc, &umsc_cmds, "USB host mass storage commands", NULL);

int main(void)
{
	int ret;

	ret = usbh_init(&uhs_ctx);
	if (ret != 0) {
		LOG_ERR("USB host init failed: %d", ret);
		return 0;
	}

	ret = usbh_enable(&uhs_ctx);
	if (ret != 0) {
		LOG_ERR("USB host enable failed: %d", ret);
		return 0;
	}

	host_enabled = true;

	LOG_INF("USB host enabled; connect a FAT U disk to J2");
	LOG_INF("shell: umsc info | umsc mount | umsc ls / | umsc cat /FILE.TXT");
	LOG_INF("read-only: no writes or formatting are issued");

	return 0;
}
