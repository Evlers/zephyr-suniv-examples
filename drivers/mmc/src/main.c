/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * SD/MMC card bring-up test for the suniv SDC0 TF slot.
 *
 * Reads the card identity sectors, verifies repeated multi-block reads, and
 * writes a pattern to the last sector before restoring the original data.
 * The test can run again from the shell with "mmc_test".
 */

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "app_watchdog.h"

#define DISK_NAME	"SD"
#define SECTOR_SIZE	512U
#define TEST_SECTORS	64U
#define BUF_SIZE	(TEST_SECTORS * SECTOR_SIZE)

static uint8_t buf[BUF_SIZE] __aligned(32);
static uint8_t check[BUF_SIZE] __aligned(32);
static uint8_t backup[SECTOR_SIZE] __aligned(32);

static uint32_t sector_count;

static int read_run(uint32_t first, uint32_t count, uint32_t *crc)
{
	uint32_t value = 0;
	int ret;

	for (uint32_t done = 0; done < count; done += TEST_SECTORS) {
		uint32_t todo = MIN(TEST_SECTORS, count - done);

		ret = disk_access_read(DISK_NAME, buf, first + done, todo);
		if (ret != 0) {
			return ret;
		}
		value = crc32_ieee_update(value, buf, todo * SECTOR_SIZE);
	}

	*crc = value;
	return 0;
}

static int test_card(void)
{
	uint32_t sector_size = 0;
	uint32_t crc_a, crc_b;
	int failures = 0;
	int ret;

	ret = disk_access_init(DISK_NAME);
	if (ret != 0) {
		printk("mmc: init failed: %d\n", ret);
		return ret;
	}

	ret = disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_COUNT, &sector_count);
	if (ret != 0 || sector_count == 0U) {
		printk("mmc: no sector count: %d\n", ret);
		return -EIO;
	}
	ret = disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_SIZE, &sector_size);
	if (ret != 0 || sector_size != SECTOR_SIZE) {
		printk("mmc: unexpected sector size: %d, %u\n", ret, sector_size);
		return -EIO;
	}

	printk("mmc: %u sectors of %u bytes (%u MiB)\n", sector_count, sector_size,
	       (uint32_t)(((uint64_t)sector_count * sector_size) >> 20));

	ret = disk_access_read(DISK_NAME, buf, 0, 1);
	if (ret != 0) {
		printk("mmc: sector 0 read failed: %d\n", ret);
		return ret;
	}
	printk("mmc: sector 0 signature %02x%02x\n", buf[510], buf[511]);
	if (buf[510] != 0x55 || buf[511] != 0xaa) {
		printk("mmc: sector 0 has no boot signature\n");
		failures++;
	}

	ret = read_run(0, TEST_SECTORS, &crc_a);
	if (ret != 0) {
		printk("mmc: first read failed: %d\n", ret);
		return ret;
	}
	ret = read_run(0, TEST_SECTORS, &crc_b);
	if (ret != 0) {
		printk("mmc: second read failed: %d\n", ret);
		return ret;
	}
	printk("mmc: first read crc %08x, second read crc %08x\n", crc_a, crc_b);
	if (crc_a != crc_b) {
		printk("mmc: repeated reads differ\n");
		failures++;
	}

	/* Exercise write and cache maintenance without disturbing the filesystem. */
	ret = disk_access_read(DISK_NAME, backup, sector_count - 1U, 1);
	if (ret != 0) {
		printk("mmc: backup read failed: %d\n", ret);
		return ret;
	}
	for (uint32_t i = 0; i < SECTOR_SIZE; i++) {
		buf[i] = (uint8_t)(i ^ 0x5aU);
	}
	ret = disk_access_write(DISK_NAME, buf, sector_count - 1U, 1);
	if (ret != 0) {
		printk("mmc: scratch write failed: %d\n", ret);
		return ret;
	}
	memset(check, 0, SECTOR_SIZE);
	ret = disk_access_read(DISK_NAME, check, sector_count - 1U, 1);
	if (ret != 0) {
		printk("mmc: scratch read failed: %d\n", ret);
		return ret;
	}
	if (memcmp(buf, check, SECTOR_SIZE) != 0) {
		printk("mmc: scratch data mismatch\n");
		failures++;
	}

	ret = disk_access_write(DISK_NAME, backup, sector_count - 1U, 1);
	if (ret != 0) {
		printk("mmc: restore failed: %d\n", ret);
		return ret;
	}
	memset(check, 0, SECTOR_SIZE);
	ret = disk_access_read(DISK_NAME, check, sector_count - 1U, 1);
	if (ret != 0) {
		printk("mmc: restore read failed: %d\n", ret);
		return ret;
	}
	if (memcmp(backup, check, SECTOR_SIZE) != 0) {
		printk("mmc: restore mismatch\n");
		failures++;
	}

	printk("mmc: %s (%d failures)\n", failures == 0 ? "PASS" : "FAIL", failures);
	return failures == 0 ? 0 : -EIO;
}

static int cmd_mmc_test(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "mmc: starting test");
	test_card();
	return 0;
}

SHELL_CMD_REGISTER(mmc_test, NULL, "Run the SD card read/write test", cmd_mmc_test);

int main(void)
{
	printk("mmc: suniv TF card test\n");
	test_card();
	printk("mmc: ready, use mmc_test to run again\n");


	app_watchdog_run();
	return 0;
}
