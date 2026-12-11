/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MangoPi R3 USB OTG mass storage example.
 *
 * The device exposes one SCSI logical unit backed by a dedicated 4 MiB RAM
 * disk. Nothing touches the TF card, the SPI NOR flash or any other
 * persistent media. The LUN deliberately has no filesystem: the point of the
 * sample is to verify the MSC/SCSI block path (INQUIRY, READ CAPACITY,
 * READ(10), WRITE(10)) without depending on a filesystem stack.
 *
 * The shell commands let the two sides be checked independently:
 *
 *   msc info                    disk geometry and status
 *   msc fill <lba> <count>      fill sectors with the test pattern
 *   msc crc <lba> <count>       CRC32 of the sectors as stored on the disk
 *   msc verify <lba> <count>    compare the sectors with the test pattern
 *
 * The test pattern for byte offset N (relative to <lba>) is
 * (N * 37 + 11) & 0xff. A host writes the same pattern to a range, reads it
 * back, and runs "msc verify" to prove that the host-to-device direction and
 * the device-to-host direction both work.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/usb/class/usbd_msc.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/sys/crc.h>

#include <stdlib.h>

#include "app_watchdog.h"

LOG_MODULE_REGISTER(usb_msc_sample, LOG_LEVEL_INF);

#define SAMPLE_VID		0x2fe3
#define SAMPLE_PID		0x0002

/* Must match the zephyr,ram-disk node in app.overlay. */
#define DISK_NAME		"RAM"
#define DISK_SECTORS		8192U
#define DISK_SECTOR_SIZE	512U
#define IO_SECTORS		2U	/* one 1 KiB chunk per disk access */

USBD_DEVICE_DEFINE(msc_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
		   SAMPLE_VID, SAMPLE_PID);

USBD_DESC_LANG_DEFINE(msc_lang);
USBD_DESC_MANUFACTURER_DEFINE(msc_mfr, "MangoPi");
USBD_DESC_PRODUCT_DEFINE(msc_product, "MangoPi R3 MSC RAM Disk");
USBD_DESC_CONFIG_DEFINE(msc_fs_cfg_desc, "FS Configuration");
USBD_DESC_CONFIG_DEFINE(msc_hs_cfg_desc, "HS Configuration");
USBD_CONFIGURATION_DEFINE(msc_fs_config, 0, 100, &msc_fs_cfg_desc);
USBD_CONFIGURATION_DEFINE(msc_hs_config, 0, 100, &msc_hs_cfg_desc);

USBD_DEFINE_MSC_LUN(ram0, DISK_NAME, "MangoPi", "R3 MSC RAM", "1.00");

static uint8_t io_buf[IO_SECTORS * DISK_SECTOR_SIZE];

static uint8_t pattern_byte(size_t offset)
{
	return (uint8_t)((offset * 37U + 11U) & 0xFFU);
}

static int disk_geometry(uint32_t *sectors, uint32_t *sector_size)
{
	int ret;

	ret = disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_COUNT, sectors);
	if (ret != 0) {
		return ret;
	}

	return disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_SIZE,
				 sector_size);
}

/*
 * Walk a sector range and either fill it with the pattern, compute its
 * CRC32, or compare it with the pattern. The same chunking is used for all
 * three operations so a host can reproduce the CRC.
 */
static int range_op(uint32_t lba, uint32_t count, bool fill, bool verify,
		    uint32_t *crc_out, uint32_t *mismatch_out)
{
	uint32_t crc = 0U;
	uint32_t mismatch = UINT32_MAX;
	uint32_t done = 0U;
	int ret = 0;

	while (done < count) {
		uint32_t chunk = MIN(IO_SECTORS, count - done);
		size_t bytes = (size_t)chunk * DISK_SECTOR_SIZE;

		if (fill) {
			for (size_t i = 0; i < bytes; i++) {
				io_buf[i] = pattern_byte((size_t)done * DISK_SECTOR_SIZE + i);
			}

			ret = disk_access_write(DISK_NAME, io_buf, lba + done, chunk);
			if (ret != 0) {
				return ret;
			}
		} else {
			ret = disk_access_read(DISK_NAME, io_buf, lba + done, chunk);
			if (ret != 0) {
				return ret;
			}
		}

		if (verify) {
			for (size_t i = 0; i < bytes; i++) {
				uint8_t expected =
					pattern_byte((size_t)done * DISK_SECTOR_SIZE + i);

				if (io_buf[i] != expected) {
					mismatch = ((lba + done) * DISK_SECTOR_SIZE) + i;
					break;
				}
			}
		}

		crc = crc32_ieee_update(crc, io_buf, bytes);
		done += chunk;

		if (mismatch != UINT32_MAX) {
			break;
		}
	}

	if (crc_out != NULL) {
		*crc_out = crc;
	}
	if (mismatch_out != NULL) {
		*mismatch_out = mismatch;
	}

	return 0;
}

static int parse_range(const struct shell *sh, size_t argc, char **argv,
		       uint32_t *lba, uint32_t *count)
{
	unsigned long first;
	unsigned long sectors;

	if (argc < 3) {
		return -EINVAL;
	}

	first = strtoul(argv[1], NULL, 0);
	sectors = strtoul(argv[2], NULL, 0);

	if (sectors == 0U || first >= DISK_SECTORS ||
	    sectors > DISK_SECTORS - first) {
		shell_error(sh, "range must be within 0..%u sectors", DISK_SECTORS);
		return -EINVAL;
	}

	*lba = (uint32_t)first;
	*count = (uint32_t)sectors;

	return 0;
}

static int cmd_msc_info(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t sectors = 0U;
	uint32_t sector_size = 0U;
	int status;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	status = disk_access_status(DISK_NAME);

	ret = disk_geometry(&sectors, &sector_size);
	if (ret != 0) {
		shell_error(sh, "cannot query %s disk: %d", DISK_NAME, ret);
		return ret;
	}

	shell_print(sh, "%s: status %d, %u sectors x %u bytes = %u KiB",
		    DISK_NAME, status, sectors, sector_size,
		    (sectors * sector_size) / 1024U);

	return 0;
}

static int cmd_msc_fill(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t lba;
	uint32_t count;
	uint32_t crc = 0U;
	int ret;

	ret = parse_range(sh, argc, argv, &lba, &count);
	if (ret != 0) {
		return ret;
	}

	ret = range_op(lba, count, true, false, &crc, NULL);
	if (ret != 0) {
		shell_error(sh, "write failed: %d", ret);
		return ret;
	}

	shell_print(sh, "filled %u sectors at LBA %u, CRC32 %08x", count, lba, crc);

	return 0;
}

static int cmd_msc_crc(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t lba;
	uint32_t count;
	uint32_t crc = 0U;
	int ret;

	ret = parse_range(sh, argc, argv, &lba, &count);
	if (ret != 0) {
		return ret;
	}

	ret = range_op(lba, count, false, false, &crc, NULL);
	if (ret != 0) {
		shell_error(sh, "read failed: %d", ret);
		return ret;
	}

	shell_print(sh, "%u sectors at LBA %u, CRC32 %08x", count, lba, crc);

	return 0;
}

static int cmd_msc_verify(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t lba;
	uint32_t count;
	uint32_t mismatch = UINT32_MAX;
	int ret;

	ret = parse_range(sh, argc, argv, &lba, &count);
	if (ret != 0) {
		return ret;
	}

	ret = range_op(lba, count, false, true, NULL, &mismatch);
	if (ret != 0) {
		shell_error(sh, "read failed: %d", ret);
		return ret;
	}

	if (mismatch != UINT32_MAX) {
		shell_error(sh, "pattern mismatch at byte %u", mismatch);
		return -EIO;
	}

	shell_print(sh, "%u sectors at LBA %u match the test pattern", count, lba);

	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(msc_cmds,
	SHELL_CMD(info, NULL, "Show RAM disk geometry and status", cmd_msc_info),
	SHELL_CMD_ARG(fill, NULL, "Fill sectors: fill <lba> <count>",
		      cmd_msc_fill, 3, 0),
	SHELL_CMD_ARG(crc, NULL, "CRC32 of sectors: crc <lba> <count>",
		      cmd_msc_crc, 3, 0),
	SHELL_CMD_ARG(verify, NULL, "Verify test pattern: verify <lba> <count>",
		      cmd_msc_verify, 3, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(msc, &msc_cmds, "USB MSC RAM disk commands", NULL);

static int usb_device_init(void)
{
	int ret;

	ret = usbd_add_descriptor(&msc_usbd, &msc_lang);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&msc_usbd, &msc_mfr);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&msc_usbd, &msc_product);
	if (ret != 0) {
		return ret;
	}

	if (USBD_SUPPORTS_HIGH_SPEED &&
	    usbd_caps_speed(&msc_usbd) == USBD_SPEED_HS) {
		ret = usbd_add_configuration(&msc_usbd, USBD_SPEED_HS,
					     &msc_hs_config);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_register_all_classes(&msc_usbd, USBD_SPEED_HS, 1,
						NULL);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_device_set_code_triple(&msc_usbd, USBD_SPEED_HS,
						  0, 0, 0);
		if (ret != 0) {
			return ret;
		}
	}

	ret = usbd_add_configuration(&msc_usbd, USBD_SPEED_FS, &msc_fs_config);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_register_all_classes(&msc_usbd, USBD_SPEED_FS, 1, NULL);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_device_set_code_triple(&msc_usbd, USBD_SPEED_FS, 0, 0, 0);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_init(&msc_usbd);
	if (ret != 0) {
		return ret;
	}

	return usbd_enable(&msc_usbd);
}

int main(void)
{
	uint32_t sectors = 0U;
	uint32_t sector_size = 0U;
	int ret;

	ret = disk_access_ioctl(DISK_NAME, DISK_IOCTL_CTRL_INIT, NULL);
	if (ret != 0) {
		LOG_ERR("RAM disk init failed: %d", ret);
		return 0;
	}

	(void)disk_geometry(&sectors, &sector_size);
	LOG_INF("RAM disk: %u sectors x %u bytes = %u KiB", sectors,
		sector_size, (sectors * sector_size) / 1024U);

	ret = usb_device_init();
	if (ret != 0) {
		LOG_ERR("USB device initialization failed: %d", ret);
		return 0;
	}

	LOG_INF("USB MSC enabled; raw block device, no filesystem");
	LOG_INF("Host test: fill/crc/verify <lba> <count> from the shell");


	app_watchdog_run();
	return 0;
}
