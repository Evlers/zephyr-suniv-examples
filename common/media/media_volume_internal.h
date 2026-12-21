/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal interface between the persistent media volume manager and the
 * optional USB MSC device backend.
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

struct shell;

/** Wake the media manager thread. */
void media_volume_notify(void);

#if MEDIA_USB_DEVICE
/** Initialize USB MSC device stack and proxy disks. */
int media_usb_msc_init(void);

/** True while the USB MSC device is enabled and configured by a host. */
bool media_usb_msc_active(void);

/** True while at least one exported volume still holds a raw disk reference. */
bool media_volume_any_exported(void);

/** Snapshot volume state for the `usb_msc status` command. */
void media_volume_get_status(enum media_volume_id id, bool *mounted, bool *exported, bool *ready,
			     bool *read_only);

/* Proxy disk operations serviced by the volume manager. */
int media_volume_export_status(enum media_volume_id id);
int media_volume_export_read(enum media_volume_id id, uint8_t *data_buf, uint32_t start_sector,
			     uint32_t num_sector);
int media_volume_export_write(enum media_volume_id id, const uint8_t *data_buf,
			      uint32_t start_sector, uint32_t num_sector);
int media_volume_export_ioctl(enum media_volume_id id, uint8_t cmd, void *buff);
#endif /* MEDIA_USB_DEVICE */

#endif /* MEDIA_VOLUME_INTERNAL_H_ */
