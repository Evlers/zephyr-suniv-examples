/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal read-only FAT16/FAT32 reader for the USB host MSC sample.
 *
 * The reader is deliberately independent of Zephyr's filesystem stack: the
 * workspace does not currently build the ELM FatFS module, and the sample
 * only needs to enumerate a directory and read a file from a USB flash drive.
 * All accesses go through usbh_msc_read_blocks(); nothing is written.
 */

#ifndef FAT_READ_H_
#define FAT_READ_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/shell/shell.h>

#define FAT_NAME_MAX		256
#define FAT_CLUSTER_BUF_MAX	32768U
#define FAT_SECTOR_SIZE		512U

struct fat_dirent {
	char name[FAT_NAME_MAX];
	uint8_t attr;
	uint32_t cluster;
	uint32_t size;
};

struct fat_fs {
	bool mounted;
	uint8_t type;		/* 16 or 32 */
	uint8_t spc;		/* sectors per cluster */
	uint8_t nfats;
	uint16_t bps;
	uint16_t root_entries;
	uint16_t fat_size;
	uint32_t part_lba;
	uint32_t fat_lba;
	uint32_t root_lba;
	uint32_t root_dir_sectors;
	uint32_t data_lba;
	uint32_t total_clusters;
	uint32_t root_cluster;
	uint32_t sector_cache_lba;
	uint8_t sector[512];
	uint8_t cluster[FAT_CLUSTER_BUF_MAX];
};

/**
 * @brief Mount the first FAT16/FAT32 partition or superfloppy.
 *
 * @param[in,out] fs Reader context.
 *
 * @retval 0 Success.
 * @retval -ENODEV No mass storage device.
 * @retval -ENOTSUP Not a FAT16/FAT32 volume or unsupported layout.
 * @retval -EIO Device or filesystem read error.
 */
int fat_mount(struct fat_fs *fs);

/**
 * @brief List a directory.
 *
 * @param[in] fs   Mounted reader.
 * @param[in] path Directory path, "/" for the volume root.
 * @param[in] sh   Shell for output.
 *
 * @retval 0 Success.
 */
int fat_list(struct fat_fs *fs, const char *path, const struct shell *sh);

/**
 * @brief Read a file, print its size and CRC32.
 *
 * @param[in] fs   Mounted reader.
 * @param[in] path File path.
 * @param[in] sh   Shell for output.
 *
 * @retval 0 Success.
 */
int fat_cat(struct fat_fs *fs, const char *path, const struct shell *sh);

#endif /* FAT_READ_H_ */
