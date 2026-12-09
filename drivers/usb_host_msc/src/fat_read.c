/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal read-only FAT16/FAT32 reader. See fat_read.h for scope.
 */

#include "fat_read.h"

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/usb/class/usbh_msc.h>

LOG_MODULE_REGISTER(fat_read, LOG_LEVEL_INF);

#define FAT_ATTR_DIR		0x10U
#define FAT_ATTR_LFN		0x0FU
#define FAT_ATTR_VOLUME		0x08U
#define FAT_END_OF_CHAIN	0x0FFFFFFFU

struct scan_state {
	uint16_t lfn[FAT_NAME_MAX];
	bool lfn_valid;
};

struct find_ctx {
	const char *name;
	bool found;
	struct fat_dirent entry;
};

typedef int (*fat_dir_cb_t)(void *arg, const struct fat_dirent *entry);

static bool name_eq_ci(const char *a, const char *b)
{
	while (*a != '\0' && *b != '\0') {
		char ca = *a++;
		char cb = *b++;

		if (ca >= 'A' && ca <= 'Z') {
			ca += 'a' - 'A';
		}
		if (cb >= 'A' && cb <= 'Z') {
			cb += 'a' - 'A';
		}
		if (ca != cb) {
			return false;
		}
	}

	return *a == '\0' && *b == '\0';
}

static bool has_more_components(const char *path)
{
	while (*path == '/') {
		path++;
	}

	return *path != '\0';
}

static bool next_component(const char **path, char *comp, size_t comp_size)
{
	const char *p = *path;
	size_t n = 0U;

	while (*p == '/') {
		p++;
	}

	if (*p == '\0') {
		*path = p;
		return false;
	}

	while (*p != '\0' && *p != '/' && n + 1U < comp_size) {
		comp[n++] = *p++;
	}

	comp[n] = '\0';
	*path = p;

	return true;
}

static int fat_read_sector(struct fat_fs *fs, uint32_t lba, uint8_t *buf)
{
	return usbh_msc_read_blocks(lba, buf, 1U);
}

static int fat_read_cluster(struct fat_fs *fs, uint32_t cluster, uint8_t *buf)
{
	uint32_t lba;

	if (cluster < 2U || cluster >= fs->total_clusters + 2U) {
		return -EIO;
	}

	lba = fs->data_lba + (cluster - 2U) * fs->spc;

	return usbh_msc_read_blocks(lba, buf, fs->spc);
}

static uint32_t fat_next_cluster(struct fat_fs *fs, uint32_t cluster)
{
	uint32_t offset = (fs->type == 32U) ? cluster * 4U : cluster * 2U;
	uint32_t sector = fs->fat_lba + offset / FAT_SECTOR_SIZE;
	uint32_t within = offset % FAT_SECTOR_SIZE;
	uint32_t value;

	if (sector != fs->sector_cache_lba) {
		if (fat_read_sector(fs, sector, fs->sector) != 0) {
			return FAT_END_OF_CHAIN;
		}
		fs->sector_cache_lba = sector;
	}

	if (fs->type == 32U) {
		value = sys_get_le32(&fs->sector[within]) & 0x0FFFFFFFU;
		if (value >= 0x0FFFFFF8U) {
			return FAT_END_OF_CHAIN;
		}
	} else {
		value = sys_get_le16(&fs->sector[within]);
		if (value >= 0xFFF8U) {
			return FAT_END_OF_CHAIN;
		}
	}

	return value;
}

static void lfn_store(struct scan_state *state, const uint8_t *entry)
{
	uint8_t seq = entry[0] & 0x1FU;
	size_t base = (seq == 0U) ? 0U : (seq - 1U) * 13U;

	if (base + 13U > ARRAY_SIZE(state->lfn)) {
		return;
	}

	for (size_t i = 0U; i < 5U; i++) {
		state->lfn[base + i] = sys_get_le16(&entry[1U + 2U * i]);
	}
	for (size_t i = 0U; i < 6U; i++) {
		state->lfn[base + 5U + i] = sys_get_le16(&entry[14U + 2U * i]);
	}
	for (size_t i = 0U; i < 2U; i++) {
		state->lfn[base + 11U + i] = sys_get_le16(&entry[28U + 2U * i]);
	}

	state->lfn_valid = true;
}

static void build_short_name(const uint8_t *entry, char *name, size_t len)
{
	size_t n = 0U;

	for (size_t i = 0U; i < 8U && entry[i] != ' '; i++) {
		if (n + 1U < len) {
			name[n++] = (entry[i] == 0x05U) ? (char)0xE5 :
							  (char)entry[i];
		}
	}

	if (entry[8] != ' ' && n + 1U < len) {
		name[n++] = '.';
		for (size_t i = 8U; i < 11U && entry[i] != ' '; i++) {
			if (n + 1U < len) {
				name[n++] = (char)entry[i];
			}
		}
	}

	name[n] = '\0';
}

static void build_lfn_name(const struct scan_state *state, char *name,
			   size_t len)
{
	size_t n = 0U;

	for (size_t i = 0U; i < ARRAY_SIZE(state->lfn) && n + 1U < len; i++) {
		uint16_t c = state->lfn[i];

		if (c == 0U || c == 0xFFFFU) {
			break;
		}

		name[n++] = (c < 0x80U) ? (char)c : '?';
	}

	name[n] = '\0';
}

static int scan_dir_buffer(struct fat_fs *fs, const uint8_t *buf, size_t len,
			   struct scan_state *state, fat_dir_cb_t cb, void *arg)
{
	for (size_t off = 0U; off + 32U <= len; off += 32U) {
		const uint8_t *entry = &buf[off];
		struct fat_dirent dirent = { 0 };
		uint8_t attr = entry[11];
		int ret;

		if (entry[0] == 0x00U) {
			return 1;	/* end of directory */
		}

		if (entry[0] == 0xE5U) {
			state->lfn_valid = false;
			continue;
		}

		if (attr == FAT_ATTR_LFN) {
			lfn_store(state, entry);
			continue;
		}

		if ((attr & FAT_ATTR_VOLUME) != 0U) {
			state->lfn_valid = false;
			continue;
		}

		if (state->lfn_valid) {
			build_lfn_name(state, dirent.name, sizeof(dirent.name));
		} else {
			build_short_name(entry, dirent.name, sizeof(dirent.name));
		}

		dirent.attr = attr;
		dirent.cluster = sys_get_le16(&entry[26]);
		if (fs->type == 32U) {
			dirent.cluster |= (uint32_t)sys_get_le16(&entry[20]) << 16;
		}
		dirent.size = sys_get_le32(&entry[28]);

		state->lfn_valid = false;

		ret = cb(arg, &dirent);
		if (ret != 0) {
			return ret;
		}
	}

	return 0;
}

static int fat_iterate(struct fat_fs *fs, uint32_t start_cluster, bool is_root,
		       fat_dir_cb_t cb, void *arg)
{
	struct scan_state state = { 0 };
	uint32_t cluster = start_cluster;
	uint32_t guard = 0U;

	if (is_root && fs->type == 16U) {
		for (uint32_t s = 0U; s < fs->root_dir_sectors; s++) {
			int ret = fat_read_sector(fs, fs->root_lba + s,
						  fs->sector);

			if (ret != 0) {
				return ret;
			}

			ret = scan_dir_buffer(fs, fs->sector, FAT_SECTOR_SIZE,
					      &state, cb, arg);
			if (ret != 0) {
				return (ret < 0) ? ret : 0;
			}
		}

		return 0;
	}

	while (cluster >= 2U && cluster < fs->total_clusters + 2U) {
		int ret = fat_read_cluster(fs, cluster, fs->cluster);

		if (ret != 0) {
			return ret;
		}

		ret = scan_dir_buffer(fs, fs->cluster,
				      (size_t)fs->spc * FAT_SECTOR_SIZE,
				      &state, cb, arg);
		if (ret != 0) {
			return (ret < 0) ? ret : 0;
		}

		if (++guard > fs->total_clusters + 2U) {
			return -EIO;
		}

		cluster = fat_next_cluster(fs, cluster);
	}

	return 0;
}

static int find_cb(void *arg, const struct fat_dirent *entry)
{
	struct find_ctx *ctx = arg;

	if (name_eq_ci(entry->name, ctx->name)) {
		ctx->entry = *entry;
		ctx->found = true;
		return 1;
	}

	return 0;
}

static int fat_lookup(struct fat_fs *fs, const char *path,
		      struct fat_dirent *out)
{
	struct fat_dirent current = {
		.name = "/",
		.attr = FAT_ATTR_DIR,
		.cluster = fs->root_cluster,
	};
	const char *p = path;
	char comp[FAT_NAME_MAX];
	uint32_t cluster = fs->root_cluster;
	bool is_root = true;

	while (next_component(&p, comp, sizeof(comp))) {
		struct find_ctx ctx = { .name = comp };
		int ret;

		ret = fat_iterate(fs, cluster, is_root, find_cb, &ctx);
		if (ret != 0) {
			return ret;
		}

		if (!ctx.found) {
			return -ENOENT;
		}

		if (has_more_components(p) &&
		    (ctx.entry.attr & FAT_ATTR_DIR) == 0U) {
			return -ENOTDIR;
		}

		current = ctx.entry;
		cluster = current.cluster;
		is_root = false;
	}

	*out = current;

	return 0;
}

static int list_cb(void *arg, const struct fat_dirent *entry)
{
	const struct shell *sh = arg;

	shell_print(sh, "%c %8u  %s",
		    (entry->attr & FAT_ATTR_DIR) != 0U ? 'D' : 'F',
		    entry->size, entry->name);

	return 0;
}

int fat_mount(struct fat_fs *fs)
{
	struct usbh_msc_info info;
	uint8_t boot[FAT_SECTOR_SIZE];
	uint32_t part_lba = 0U;
	uint32_t total_sectors;
	uint32_t fat_sectors;
	uint32_t overhead;
	int ret;

	memset(fs, 0, sizeof(*fs));

	ret = usbh_msc_get_info(&info);
	if (ret != 0) {
		return ret;
	}

	if (info.block_size != FAT_SECTOR_SIZE) {
		LOG_ERR("unsupported device block size %u", info.block_size);
		return -ENOTSUP;
	}

	ret = fat_read_sector(fs, 0U, boot);
	if (ret != 0) {
		return ret;
	}

	/*
	 * A superfloppy has the FAT boot sector at LBA 0. Only parse an MBR
	 * when sector 0 does not already look like a 512-byte FAT boot sector.
	 */
	if (sys_get_le16(&boot[510]) == 0xAA55U &&
	    sys_get_le16(&boot[11]) != FAT_SECTOR_SIZE) {
		for (size_t i = 0U; i < 4U; i++) {
			const uint8_t *part = &boot[446U + 16U * i];
			uint8_t type = part[4];

			if ((type == 0x01U || type == 0x04U || type == 0x06U ||
			     type == 0x0BU || type == 0x0CU ||
			     type == 0x0EU) &&
			    sys_get_le32(&part[8]) != 0U) {
				part_lba = sys_get_le32(&part[8]);
				break;
			}
		}
	}

	if (part_lba != 0U) {
		ret = fat_read_sector(fs, part_lba, boot);
		if (ret != 0) {
			return ret;
		}
	}

	fs->bps = sys_get_le16(&boot[11]);
	fs->spc = boot[13];
	fs->root_entries = sys_get_le16(&boot[17]);
	fat_sectors = sys_get_le16(&boot[22]);
	if (fat_sectors == 0U) {
		fat_sectors = sys_get_le32(&boot[36]);
	}
	total_sectors = sys_get_le16(&boot[19]);
	if (total_sectors == 0U) {
		total_sectors = sys_get_le32(&boot[32]);
	}
	fs->nfats = boot[16];
	fs->root_cluster = sys_get_le32(&boot[44]);
	fs->part_lba = part_lba;

	if (sys_get_le16(&boot[510]) != 0xAA55U ||
	    fs->bps != FAT_SECTOR_SIZE || fs->spc == 0U ||
	    fs->spc > 64U || (fs->spc & (fs->spc - 1U)) != 0U ||
	    fs->nfats == 0U || fat_sectors == 0U ||
	    total_sectors == 0U || sys_get_le16(&boot[14]) == 0U) {
		LOG_ERR("not a supported FAT volume");
		return -ENOTSUP;
	}

	fs->fat_size = (uint16_t)MIN(fat_sectors, 0xFFFFU);
	fs->root_dir_sectors = (fs->root_entries * 32U +
				FAT_SECTOR_SIZE - 1U) / FAT_SECTOR_SIZE;
	fs->fat_lba = fs->part_lba + sys_get_le16(&boot[14]);
	fs->root_lba = fs->fat_lba + (uint32_t)fs->nfats * fat_sectors;
	fs->data_lba = fs->root_lba + fs->root_dir_sectors;

	overhead = sys_get_le16(&boot[14]) +
		   (uint32_t)fs->nfats * fat_sectors +
		   fs->root_dir_sectors;

	if (total_sectors <= overhead) {
		return -ENOTSUP;
	}

	fs->total_clusters = (total_sectors - overhead) / fs->spc;

	if (fs->total_clusters < 4085U) {
		LOG_ERR("FAT12 is not supported (%u clusters)",
			fs->total_clusters);
		return -ENOTSUP;
	}

	fs->type = (fs->total_clusters < 65525U) ? 16U : 32U;

	if (fs->type == 32U) {
		if (fs->root_cluster < 2U) {
			return -ENOTSUP;
		}
		fs->root_dir_sectors = 0U;
		fs->data_lba = fs->fat_lba + (uint32_t)fs->nfats * fat_sectors;
	}

	fs->sector_cache_lba = UINT32_MAX;
	fs->mounted = true;

	LOG_INF("FAT%u: partition LBA %u, %u clusters of %u bytes, %u MiB",
		fs->type, fs->part_lba, fs->total_clusters,
		(uint32_t)fs->spc * FAT_SECTOR_SIZE,
		(uint32_t)(((uint64_t)total_sectors * FAT_SECTOR_SIZE) /
			   (1024U * 1024U)));

	return 0;
}

int fat_list(struct fat_fs *fs, const char *path, const struct shell *sh)
{
	struct fat_dirent entry;
	bool root;
	int ret;

	if (!fs->mounted) {
		return -ENODEV;
	}

	root = (path == NULL || path[0] == '\0' ||
		(path[0] == '/' && path[1] == '\0'));

	if (root) {
		entry.cluster = fs->root_cluster;
		entry.attr = FAT_ATTR_DIR;
	} else {
		ret = fat_lookup(fs, path, &entry);
		if (ret != 0) {
			return ret;
		}
		if ((entry.attr & FAT_ATTR_DIR) == 0U) {
			return -ENOTDIR;
		}
	}

	shell_print(sh, "directory %s:", root ? "/" : path);

	return fat_iterate(fs, entry.cluster, root, list_cb, (void *)sh);
}

int fat_cat(struct fat_fs *fs, const char *path, const struct shell *sh)
{
	struct fat_dirent entry;
	uint32_t cluster;
	uint32_t remaining;
	uint32_t total = 0U;
	uint32_t crc = 0U;
	uint8_t first[32];
	size_t first_len = 0U;
	int ret;

	if (!fs->mounted) {
		return -ENODEV;
	}

	ret = fat_lookup(fs, path, &entry);
	if (ret != 0) {
		return ret;
	}

	if ((entry.attr & FAT_ATTR_DIR) != 0U) {
		return -EISDIR;
	}

	if (entry.cluster < 2U || entry.size == 0U) {
		shell_print(sh, "%s: empty file", path);
		return 0;
	}

	cluster = entry.cluster;
	remaining = entry.size;

	while (remaining > 0U && cluster >= 2U &&
	       cluster < fs->total_clusters + 2U) {
		size_t chunk = MIN((size_t)remaining,
				   (size_t)fs->spc * FAT_SECTOR_SIZE);

		ret = fat_read_cluster(fs, cluster, fs->cluster);
		if (ret != 0) {
			return ret;
		}

		crc = crc32_ieee_update(crc, fs->cluster, chunk);

		for (size_t i = 0U; i < chunk && first_len < sizeof(first);
		     i++) {
			first[first_len++] = fs->cluster[i];
		}

		remaining -= chunk;
		total += chunk;

		if (remaining == 0U) {
			break;
		}

		cluster = fat_next_cluster(fs, cluster);
	}

	shell_print(sh, "%s: %u bytes read, CRC32 %08x", path, total, crc);

	if (first_len > 0U) {
		char line[16U * 3U + 1U];
		size_t shown = MIN(first_len, 16U);

		for (size_t i = 0U; i < shown; i++) {
			snprintk(&line[i * 3U], sizeof(line) - i * 3U, "%02x ",
				 first[i]);
		}

		shell_print(sh, "first %u bytes: %s", shown, line);
	}

	return (remaining == 0U) ? 0 : -EIO;
}
