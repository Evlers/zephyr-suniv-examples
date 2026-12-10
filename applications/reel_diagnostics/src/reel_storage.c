/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Storage backend: SPI NOR through the flash API and the TF card through the
 * disk access API.  Everything here is read-only; the diagnostics application
 * never erases, programs or writes storage.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/util.h>

#include "reel_backend.h"
#include "reel_internal.h"

#if IS_ENABLED(CONFIG_FLASH) && DT_NODE_HAS_STATUS(DT_NODELABEL(flash0), okay)
#define REEL_HAS_NOR 1
static const struct device *const nor_dev = DEVICE_DT_GET(DT_NODELABEL(flash0));
#else
#define REEL_HAS_NOR 0
#endif

#if IS_ENABLED(CONFIG_DISK_ACCESS) && DT_NODE_HAS_STATUS(DT_NODELABEL(mmc0), okay)
#define REEL_HAS_TF 1
#define TF_DISK_NAME "SD"
static const struct device *const sdhc_dev = DEVICE_DT_GET(DT_NODELABEL(mmc0));
K_MUTEX_DEFINE(tf_lock);
#else
#define REEL_HAS_TF 0
#endif

void reel_cap_nor(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "storage-nor" };

#if REEL_HAS_NOR
	if (!device_is_ready(nor_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "SPI NOR device not ready";
		cap->device = nor_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = nor_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_FLASH/CONFIG_SPI_NOR not enabled";
#endif
}

void reel_cap_tf(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "storage-tf" };

#if REEL_HAS_TF
	if (!device_is_ready(sdhc_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "SDHC controller not ready";
		cap->device = sdhc_dev->name;
		return;
	}

	/* Controller readiness does not imply a card; that is checked by the
	 * information and read calls, which return -ENODEV without a card. */
	cap->avail = REEL_AVAIL_READY;
	cap->device = sdhc_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_DISK_ACCESS not enabled or SDHC node disabled";
#endif
}

int reel_nor_get_info(struct reel_storage_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

#if REEL_HAS_NOR
	struct flash_pages_info page;
	uint64_t size;
	int ret;

	if (!device_is_ready(nor_dev)) {
		return -ENODEV;
	}

	ret = flash_get_size(nor_dev, &size);
	if (ret != 0) {
		return ret;
	}
	ret = flash_get_page_info_by_offs(nor_dev, 0U, &page);
	if (ret != 0) {
		return ret;
	}

	out->sector_count = (uint32_t)(size / page.size);
	out->sector_size = page.size;
	out->size_bytes = size;

	return 0;
#else
	ARG_UNUSED(out);
	return -ENOTSUP;
#endif
}

int reel_nor_read(uint32_t offset, void *buf, size_t len)
{
#if REEL_HAS_NOR
	if (buf == NULL || len == 0U) {
		return -EINVAL;
	}
	if (!device_is_ready(nor_dev)) {
		return -ENODEV;
	}

	return flash_read(nor_dev, offset, buf, len);
#else
	ARG_UNUSED(offset);
	ARG_UNUSED(buf);
	ARG_UNUSED(len);
	return -ENOTSUP;
#endif
}

int reel_tf_get_info(struct reel_storage_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

#if REEL_HAS_TF
	uint32_t sector_count = 0U;
	uint32_t sector_size = 0U;
	int ret;

	k_mutex_lock(&tf_lock, K_FOREVER);
	ret = disk_access_init(TF_DISK_NAME);
	if (ret != 0) {
		ret = -ENODEV;
		goto unlock;
	}

	ret = disk_access_ioctl(TF_DISK_NAME, DISK_IOCTL_GET_SECTOR_COUNT, &sector_count);
	if (ret == 0) {
		ret = disk_access_ioctl(TF_DISK_NAME, DISK_IOCTL_GET_SECTOR_SIZE, &sector_size);
	}
	(void)disk_access_ioctl(TF_DISK_NAME, DISK_IOCTL_CTRL_DEINIT, NULL);
	if (ret == 0 && (sector_count == 0U || sector_size == 0U)) {
		ret = -EIO;
	}
	if (ret == 0) {
		out->sector_count = sector_count;
		out->sector_size = sector_size;
		out->size_bytes = (uint64_t)sector_count * sector_size;
	}

unlock:
	k_mutex_unlock(&tf_lock);
	return ret;
#else
	ARG_UNUSED(out);
	return -ENOTSUP;
#endif
}

int reel_tf_read(uint32_t sector, void *buf, size_t count)
{
#if REEL_HAS_TF
	int ret;

	if (buf == NULL || count == 0U || count > UINT32_MAX) {
		return -EINVAL;
	}

	k_mutex_lock(&tf_lock, K_FOREVER);
	ret = disk_access_init(TF_DISK_NAME);
	if (ret == 0) {
		ret = disk_access_read(TF_DISK_NAME, buf, sector, (uint32_t)count);
		(void)disk_access_ioctl(TF_DISK_NAME, DISK_IOCTL_CTRL_DEINIT, NULL);
	} else {
		ret = -ENODEV;
	}
	k_mutex_unlock(&tf_lock);
	return ret;
#else
	ARG_UNUSED(sector);
	ARG_UNUSED(buf);
	ARG_UNUSED(count);
	return -ENOTSUP;
#endif
}

int reel_quick_nor(const char **detail)
{
#if REEL_HAS_NOR
	struct reel_storage_info info;
	uint8_t sample[16];
	int ret;

	ret = reel_nor_get_info(&info);
	if (ret != 0) {
		*detail = "SPI NOR geometry unavailable";
		return ret;
	}

	ret = reel_nor_read(0U, sample, sizeof(sample));
	if (ret != 0) {
		*detail = "SPI NOR read failed";
		return ret;
	}

	*detail = "flash geometry and 16-byte read OK";
	return 0;
#else
	*detail = "CONFIG_FLASH/CONFIG_SPI_NOR not enabled";
	return -ENOTSUP;
#endif
}

int reel_quick_tf(const char **detail)
{
#if REEL_HAS_TF
	struct reel_storage_info info;
	uint8_t sector[512];
	int ret;

	ret = reel_tf_get_info(&info);
	if (ret == -ENODEV) {
		*detail = "no TF card present";
		return -ENODEV;
	}
	if (ret != 0) {
		*detail = "TF card information failed";
		return ret;
	}

	ret = reel_tf_read(0U, sector, 1U);
	if (ret != 0) {
		*detail = "TF sector 0 read failed";
		return ret;
	}

	*detail = "card geometry and sector 0 read OK";
	return 0;
#else
	*detail = "CONFIG_DISK_ACCESS not enabled or SDHC node disabled";
	return -ENOTSUP;
#endif
}
