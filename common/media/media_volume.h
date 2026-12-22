/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Persistent FAT volume mounts with hot-plug remounting and USB MSC sharing.
 */

#ifndef MEDIA_VOLUME_H_
#define MEDIA_VOLUME_H_

#include <stdint.h>

/** Volumes managed by the shared media mount helper. */
enum media_volume_id {
	MEDIA_VOLUME_NONE = 0,
	MEDIA_VOLUME_SD,
	MEDIA_VOLUME_USB,
	MEDIA_VOLUME_DDR,
};

/**
 * @brief Start the background volume manager.
 *
 * Mounts the available `/SD:`, `/USB:` and `/DDR:` volumes and keeps them
 * mounted across media removal and insertion. A fixed-supply host starts
 * automatically. A shared OTG port waits for the usb on command.
 * Local SD and DDR volumes are writable except in USB host builds.
 * The USB disk is always read-only. When USB device MSC is
 * configured, the device stack is started and `/SD:` and `/DDR:` are
 * exported to a PC while the USB host is attached.
 *
 * @retval 0 Volume manager started or already running.
 * @retval -ENOTSUP No supported FAT volume is built in.
 */
int media_volume_init(void);

/**
 * @brief Ensure the volume containing a path is mounted and pin it.
 *
 * The caller must call media_volume_release() after closing the file. A
 * mounted volume is validated before use and unmounted before a different or
 * reinserted medium is mounted. Volumes exported to a USB host cannot be
 * opened locally until sharing is stopped.
 *
 * @param path Absolute path starting with `/SD:`, `/USB:` or `/DDR:`.
 * @param[out] id Volume identifier pinned on success.
 *
 * @retval 0 Volume ready and pinned.
 * @retval -EINVAL Invalid argument or unsupported path prefix.
 * @retval -ENOTSUP The selected volume is not built in.
 * @retval -EBUSY The volume is exported to a USB host.
 * @retval -ENODEV No medium or a different medium is present.
 * @return Other negative mount or validation error.
 */
int media_volume_acquire(const char *path, enum media_volume_id *id);

#if defined(CONFIG_USBH_MSC_DISK) && defined(CONFIG_FILE_SYSTEM) && \
	defined(CONFIG_FAT_FILESYSTEM_ELM)
/**
 * @brief Pin the USB disk for raw reads without requiring a FAT mount.
 *
 * Call media_volume_release(MEDIA_VOLUME_USB) after the last read.
 * Physical removal is still possible. Check the media ID on every read.
 *
 * @retval 0 Disk pinned.
 * @retval -ENODEV Host stopped or no disk ready.
 * @return Other negative volume initialization error.
 */
int media_volume_acquire_usb_disk(void);
#endif

/**
 * @brief Release a file volume or raw USB disk reference.
 *
 * @param id Acquired volume ID or MEDIA_VOLUME_USB for a raw disk reference.
 */
void media_volume_release(enum media_volume_id id);

#endif /* MEDIA_VOLUME_H_ */
