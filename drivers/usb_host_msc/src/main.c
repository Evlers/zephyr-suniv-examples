/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MangoPi R3 USB host mass storage (U disk) example.
 *
 * The suniv MUSB controller is switched to the A-device (host) role and the
 * Zephyr USB host stack enumerates a USB flash drive connected to the OTG
 * connector J2. A small read-only FAT16/FAT32 reader lets the shell list
 * directories and read files.
 *
 * Everything is read-only: the MSC class only implements TEST UNIT READY,
 * INQUIRY, READ CAPACITY(10) and READ(10). No disk is formatted and no data
 * is written to the USB drive.
 *
 * Board power: the J2 VBUS pin is tied to VCCIN on the MangoPi R3, so the
 * board must be powered from the console USB port (J3) or a 5 V input while
 * the U disk is attached to J2. Verify 5 V on J2 VBUS before plugging a drive.
 */

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <zephyr/usb/class/usbh_msc.h>
#include <zephyr/usb/usbh.h>
#include <zephyr/sys/util.h>

#include "fat_read.h"

#include "app_watchdog.h"

LOG_MODULE_REGISTER(usb_host_msc_sample, LOG_LEVEL_INF);

USBH_CONTROLLER_DEFINE(uhs_ctx, DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0)));

static struct fat_fs fat;
static bool host_enabled;

static int ensure_mounted(void)
{
	if (!host_enabled) {
		return -ENODEV;
	}

	if (!usbh_msc_ready()) {
		/* The drive was removed; drop the stale FAT geometry. */
		fat.mounted = false;
		return -ENODEV;
	}

	if (fat.mounted) {
		return 0;
	}

	return fat_mount(&fat);
}

static int cmd_umsc_info(const struct shell *sh, size_t argc, char **argv)
{
	struct usbh_msc_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = usbh_msc_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "no mass storage device: %d", ret);
		return ret;
	}

	shell_print(sh, "vendor : %.8s", info.vendor);
	shell_print(sh, "product: %.16s", info.product);
	shell_print(sh, "revision: %.4s", info.revision);
	shell_print(sh, "capacity: %u blocks x %u bytes = %u KiB",
		    info.block_count, info.block_size,
		    (info.block_count / 1024U) * info.block_size);

	if (fat.mounted) {
		shell_print(sh, "filesystem: FAT%u, %u-byte clusters",
			    fat.type, (uint32_t)fat.spc * FAT_SECTOR_SIZE);
	} else {
		shell_print(sh, "filesystem: not mounted (run: umsc mount)");
	}

	return 0;
}

static int cmd_umsc_mount(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!host_enabled) {
		shell_error(sh, "USB host is not enabled");
		return -ENODEV;
	}

	if (!usbh_msc_ready()) {
		shell_error(sh, "no mass storage device");
		return -ENODEV;
	}

	ret = fat_mount(&fat);
	if (ret != 0) {
		shell_error(sh, "FAT mount failed: %d", ret);
		return ret;
	}

	shell_print(sh, "mounted FAT%u volume", fat.type);

	return 0;
}

static int cmd_umsc_ls(const struct shell *sh, size_t argc, char **argv)
{
	const char *path = (argc > 1) ? argv[1] : "/";
	int ret = ensure_mounted();

	if (ret != 0) {
		shell_error(sh, "no mounted filesystem: %d", ret);
		return ret;
	}

	ret = fat_list(&fat, path, sh);
	if (ret != 0) {
		shell_error(sh, "ls %s: %d", path, ret);
	}

	return ret;
}

static int cmd_umsc_cat(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	if (argc < 2) {
		return -EINVAL;
	}

	ret = ensure_mounted();
	if (ret != 0) {
		shell_error(sh, "no mounted filesystem: %d", ret);
		return ret;
	}

	ret = fat_cat(&fat, argv[1], sh);
	if (ret != 0) {
		shell_error(sh, "cat %s: %d", argv[1], ret);
	}

	return ret;
}

static int cmd_umsc_reset(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = usbh_msc_bot_reset();
	if (ret != 0) {
		shell_error(sh, "BOT reset failed: %d", ret);
		return ret;
	}

	fat.mounted = false;
	shell_print(sh, "BOT reset done");

	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(umsc_cmds,
	SHELL_CMD(info, NULL, "Show device capacity and filesystem", cmd_umsc_info),
	SHELL_CMD(mount, NULL, "Mount the FAT16/FAT32 volume", cmd_umsc_mount),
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

	LOG_INF("USB host enabled; connect a FAT16/FAT32 U disk to J2");
	LOG_INF("shell: umsc info | umsc mount | umsc ls / | umsc cat /FILE.TXT");
	LOG_INF("read-only: no writes or formatting are issued");


	app_watchdog_run();
	return 0;
}
