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
 * mounted across media removal and insertion. `/SD:` and `/DDR:` are
 * read-write unless the USB host configuration is selected, in which case
 * they stay read-only; `/USB:` is always read-only. When USB device MSC is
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

/**
 * @brief Release a volume pinned by media_volume_acquire().
 *
 * @param id Volume identifier returned by media_volume_acquire().
 */
void media_volume_release(enum media_volume_id id);

#endif /* MEDIA_VOLUME_H_ */
