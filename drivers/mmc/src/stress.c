/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * SD/MMC stress test commands.
 */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "shell_watchdog.h"

#define DISK_NAME		"SD"
#define SECTOR_SIZE		512U
#define CHUNK_SECTORS		512U
#define CHUNK_SIZE		(CHUNK_SECTORS * SECTOR_SIZE)
#define READ_SECTORS		(8U * 1024U * 1024U / SECTOR_SIZE)
#define READ_ITERATIONS		4
#define SCRATCH_SECTORS		(2U * 1024U * 1024U / SECTOR_SIZE)

static uint8_t io_buf[CHUNK_SIZE] __aligned(32);
static uint8_t backup[SCRATCH_SECTORS * SECTOR_SIZE] __aligned(32);

static uint32_t pattern(uint32_t index)
{
	return (index * 1664525U) + 1013904223U;
}

static void fill_pattern(uint8_t *buf, size_t len, uint32_t seed)
{
	for (size_t i = 0; i < len; i += 4) {
		uint32_t value = pattern(seed + i);

		memcpy(buf + i, &value, MIN(4U, len - i));
	}
}

static int read_chunks(uint32_t first, uint32_t sectors, uint32_t *crc)
{
	uint32_t value = 0;
	int ret;

	for (uint32_t done = 0; done < sectors; done += CHUNK_SECTORS) {
		uint32_t todo = MIN(CHUNK_SECTORS, sectors - done);

		ret = disk_access_read(DISK_NAME, io_buf, first + done, todo);
		if (ret != 0) {
			return ret;
		}
		value = crc32_ieee_update(value, io_buf, todo * SECTOR_SIZE);
		shell_watchdog_progress();
	}

	*crc = value;
	return 0;
}

static int test_reads(uint32_t sector_count)
{
	uint32_t reference = 0;
	int64_t start;
	int failures = 0;
	int ret;

	if (sector_count < READ_SECTORS) {
		printk("mmc_stress: card too small for read test\n");
		return -EINVAL;
	}

	start = k_uptime_get();
	for (int i = 0; i < READ_ITERATIONS; i++) {
		uint32_t crc;

		ret = read_chunks(0, READ_SECTORS, &crc);
		if (ret != 0) {
			printk("mmc_stress: read %d failed: %d\n", i, ret);
			return ret;
		}
		if (i == 0) {
			reference = crc;
		} else if (crc != reference) {
			printk("mmc_stress: read %d crc %08x, expected %08x\n", i, crc,
			       reference);
			failures++;
		}
	}
	start = k_uptime_get() - start;

	/* Exercise the bounce/PIO path with an intentionally unaligned buffer. */
	ret = disk_access_read(DISK_NAME, io_buf + 1, 0, 8);
	if (ret != 0) {
		printk("mmc_stress: unaligned read failed: %d\n", ret);
		return ret;
	}
	memcpy(backup, io_buf + 1, 8U * SECTOR_SIZE);
	ret = disk_access_read(DISK_NAME, io_buf, 0, 8);
	if (ret != 0) {
		printk("mmc_stress: aligned compare read failed: %d\n", ret);
		return ret;
	}
	if (memcmp(backup, io_buf, 8U * SECTOR_SIZE) != 0) {
		printk("mmc_stress: unaligned read data mismatch\n");
		failures++;
	}

	printk("mmc_stress: read %u MiB x %d, crc %08x, %lld ms\n",
	       READ_SECTORS * SECTOR_SIZE / (1024U * 1024U), READ_ITERATIONS, reference,
	       (long long)start);
	return failures;
}

static int test_write(uint32_t sector_count)
{
	uint32_t first = sector_count - SCRATCH_SECTORS;
	uint32_t backup_crc = 0;
	uint32_t restore_crc = 0;
	int failures = 0;
	int write_ret = 0;
	int ret;

	for (uint32_t done = 0; done < SCRATCH_SECTORS; done += CHUNK_SECTORS) {
		uint32_t todo = MIN(CHUNK_SECTORS, SCRATCH_SECTORS - done);

		ret = disk_access_read(DISK_NAME, backup + done * SECTOR_SIZE, first + done,
				       todo);
		if (ret != 0) {
			printk("mmc_stress: backup failed at %u: %d\n", done, ret);
			return ret;
		}
		backup_crc = crc32_ieee_update(backup_crc, backup + done * SECTOR_SIZE,
					       todo * SECTOR_SIZE);
		shell_watchdog_progress();
	}

	for (uint32_t done = 0; done < SCRATCH_SECTORS; done += CHUNK_SECTORS) {
		uint32_t todo = MIN(CHUNK_SECTORS, SCRATCH_SECTORS - done);
		uint32_t crc;

		fill_pattern(io_buf, todo * SECTOR_SIZE, done);
		crc = crc32_ieee_update(0, io_buf, todo * SECTOR_SIZE);
		ret = disk_access_write(DISK_NAME, io_buf, first + done, todo);
		if (ret != 0) {
			printk("mmc_stress: write failed at %u: %d\n", done, ret);
			write_ret = ret;
			goto restore;
		}
		ret = disk_access_read(DISK_NAME, io_buf, first + done, todo);
		if (ret != 0) {
			printk("mmc_stress: write-back read failed at %u: %d\n", done, ret);
			write_ret = ret;
			goto restore;
		}
		if (crc32_ieee_update(0, io_buf, todo * SECTOR_SIZE) != crc) {
			printk("mmc_stress: write data mismatch at %u\n", done);
			failures++;
		}
		shell_watchdog_progress();
	}

restore:
	for (uint32_t done = 0; done < SCRATCH_SECTORS; done += CHUNK_SECTORS) {
		uint32_t todo = MIN(CHUNK_SECTORS, SCRATCH_SECTORS - done);

		ret = disk_access_write(DISK_NAME, backup + done * SECTOR_SIZE, first + done,
					todo);
		if (ret != 0) {
			printk("mmc_stress: restore failed at %u: %d\n", done, ret);
			return ret;
		}
		shell_watchdog_progress();
	}

	ret = read_chunks(first, SCRATCH_SECTORS, &restore_crc);
	if (ret != 0) {
		printk("mmc_stress: restored read failed: %d\n", ret);
		return ret;
	}
	if (restore_crc != backup_crc) {
		printk("mmc_stress: restored data mismatch\n");
		failures++;
	}

	printk("mmc_stress: write/restore %u MiB at sector %u, %s\n",
	       SCRATCH_SECTORS * SECTOR_SIZE / (1024U * 1024U), first,
	       failures == 0 ? "ok" : "mismatch");
	return write_ret != 0 ? write_ret : failures;
}

static int stress_once(void)
{
	uint32_t sector_count = 0;
	uint32_t sector_size = 0;
	int failures = 0;
	int ret;

	ret = disk_access_init(DISK_NAME);
	if (ret != 0) {
		printk("mmc_stress: init failed: %d\n", ret);
		return ret;
	}
	ret = disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_COUNT, &sector_count);
	if (ret != 0 || sector_count == 0U) {
		printk("mmc_stress: no sector count: %d\n", ret);
		return -EIO;
	}
	ret = disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_SIZE, &sector_size);
	if (ret != 0 || sector_size != SECTOR_SIZE) {
		printk("mmc_stress: unexpected sector size %u: %d\n", sector_size, ret);
		return -EIO;
	}
	if (sector_count <= SCRATCH_SECTORS) {
		printk("mmc_stress: card too small for scratch test\n");
		return -EINVAL;
	}

	ret = test_reads(sector_count);
	if (ret < 0) {
		return ret;
	}
	failures += ret;

	ret = test_write(sector_count);
	if (ret < 0) {
		return ret;
	}
	failures += ret;

	printk("mmc_stress: %s (%d failures)\n", failures == 0 ? "PASS" : "FAIL", failures);
	return failures == 0 ? 0 : -EIO;
}

static int cmd_mmc_stress(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "mmc_stress: starting");
	stress_once();
	return 0;
}

SHELL_CMD_REGISTER(mmc_stress, NULL, "Run large SD read/write stress test",
		   cmd_mmc_stress);
