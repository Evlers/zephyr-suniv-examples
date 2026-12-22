/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal interface between the persistent media volume manager and the
 * optional USB host and MSC device backends.
 */

#ifndef MEDIA_VOLUME_INTERNAL_H_
#define MEDIA_VOLUME_INTERNAL_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#include "media_volume.h"

#if defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
#define MEDIA_HAS_FATFS 1
#else
#define MEDIA_HAS_FATFS 0
#endif

#if MEDIA_HAS_FATFS && (defined(CONFIG_DISK_DRIVER_SDMMC) || defined(CONFIG_DISK_DRIVER_MMC))
#define MEDIA_HAS_SD 1
#else
#define MEDIA_HAS_SD 0
#endif

#if MEDIA_HAS_FATFS && defined(CONFIG_USBH_MSC_DISK)
#define MEDIA_HAS_USB 1
#else
#define MEDIA_HAS_USB 0
#endif

#if MEDIA_HAS_FATFS && DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_disk)) &&                         \
	DT_NODE_EXISTS(DT_NODELABEL(ddr_fat_mem))
#define MEDIA_HAS_DDR 1
#else
#define MEDIA_HAS_DDR 0
#endif

#if MEDIA_HAS_SD || MEDIA_HAS_USB || MEDIA_HAS_DDR
#define MEDIA_ACTIVE 1
#else
#define MEDIA_ACTIVE 0
#endif

#if IS_ENABLED(CONFIG_USBD_MSC_CLASS) && IS_ENABLED(CONFIG_USBH_MSC_DISK)
#error "USB device MSC and USB host MSC are mutually exclusive"
#endif

#if MEDIA_ACTIVE && IS_ENABLED(CONFIG_USBD_MSC_CLASS)
#define MEDIA_USB_DEVICE 1
#else
#define MEDIA_USB_DEVICE 0
#endif

#if MEDIA_USB_DEVICE && ((MEDIA_HAS_SD + MEDIA_HAS_DDR) > CONFIG_USBD_MSC_LUNS_PER_INSTANCE)
#error "CONFIG_USBD_MSC_LUNS_PER_INSTANCE must cover the exported volumes"
#endif

#if MEDIA_HAS_USB
/**
 * @brief Start a fixed-supply host or prompt for manual boost activation.
 *
 * Called once after all volume locks and the wake semaphore are initialized.
 */
void media_usb_host_init(void);

/**
 * @brief Check whether the USB host controller is enabled.
 *
 * @retval true The controller is enabled.
 * @retval false The controller is disabled or unavailable.
 */
bool media_usb_host_enabled(void);

/**
 * @brief Switch host operation and optional boost under the USB volume lock.
 *
 * @param enable True to start the host or false to stop it.
 *
 * @retval 0 Requested state reached.
 * @retval -EBUSY External input power blocks OTG.
 * @retval -EAGAIN Previous device removal is pending.
 * @retval -ETIMEDOUT Boost startup or device removal timed out.
 * @return Other negative controller or regulator error.
 */
int media_usb_host_set_enabled(bool enable);

/**
 * @brief Serialize host transitions with mounting and disk access.
 *
 * @param enable True to start the host or false to unmount and stop it.
 *
 * @retval 0 Requested state reached.
 * @retval -EBUSY Disk is in use or external power blocks OTG.
 * @return Other negative unmount, host or power error.
 */
int media_volume_usb_set_enabled(bool enable);
#endif /* MEDIA_HAS_USB */

/**
 * @brief Wake the media manager thread.
 */
void media_volume_notify(void);

#if MEDIA_USB_DEVICE
/**
 * @brief Initialize the USB MSC device stack and proxy disks.
 *
 * @retval 0 Initialization succeeded.
 * @return Negative disk registration or USB device error.
 */
int media_usb_msc_init(void);

/**
 * @brief Check whether the host has configured the enabled MSC device.
 *
 * @retval true The host can access exported volumes.
 * @retval false The device is disabled or not configured.
 */
bool media_usb_msc_active(void);

/**
 * @brief Check for outstanding USB exports or raw disk references.
 *
 * @retval true At least one export is still active.
 * @retval false All exports have been released.
 */
bool media_volume_any_exported(void);

/**
 * @brief Snapshot the current state of a managed volume.
 *
 * @param id Volume to query.
 * @param[out] mounted Whether the local filesystem is mounted.
 * @param[out] exported Whether the disk is exported over USB.
 * @param[out] ready Whether the exported disk is ready for I/O.
 * @param[out] read_only Whether local access is read-only.
 */
void media_volume_get_status(enum media_volume_id id, bool *mounted, bool *exported, bool *ready,
			     bool *read_only);

/**
 * @brief Query an exported disk for the USB device backend.
 *
 * @param id Volume to query.
 *
 * @return Disk status flags, including DISK_STATUS_NOMEDIA if unavailable.
 */
int media_volume_export_status(enum media_volume_id id);

/**
 * @brief Read sectors from an exported disk.
 *
 * @param id Exported volume.
 * @param[out] data_buf Destination buffer.
 * @param start_sector First logical sector.
 * @param num_sector Number of sectors to read.
 *
 * @retval 0 Request completed.
 * @retval -ENODEV The exported medium is unavailable.
 * @return Other negative disk or export error.
 */
int media_volume_export_read(enum media_volume_id id, uint8_t *data_buf, uint32_t start_sector,
			     uint32_t num_sector);

/**
 * @brief Write sectors to an exported disk.
 *
 * @param id Exported volume.
 * @param data_buf Source buffer.
 * @param start_sector First logical sector.
 * @param num_sector Number of sectors to write.
 *
 * @retval 0 Request completed.
 * @retval -ENODEV The exported medium is unavailable.
 * @return Other negative disk or export error.
 */
int media_volume_export_write(enum media_volume_id id, const uint8_t *data_buf,
			      uint32_t start_sector, uint32_t num_sector);

/**
 * @brief Forward a control request to an exported disk.
 *
 * @param id Exported volume.
 * @param cmd Disk control command.
 * @param[in,out] buff Command-specific argument or NULL if unused.
 *
 * @retval 0 Request completed.
 * @retval -ENODEV The exported medium is unavailable.
 * @return Other negative disk or export error.
 */
int media_volume_export_ioctl(enum media_volume_id id, uint8_t cmd, void *buff);
#endif /* MEDIA_USB_DEVICE */

#endif /* MEDIA_VOLUME_INTERNAL_H_ */
