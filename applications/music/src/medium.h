/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * FAT volume mount lifecycle for the music application.
 */

#ifndef MUSIC_MEDIUM_H_
#define MUSIC_MEDIUM_H_

/** Mounted medium identifiers used by music_medium_prepare()/release(). */
enum music_medium_id {
	MUSIC_MEDIUM_NONE = 0,
	MUSIC_MEDIUM_SD,
	MUSIC_MEDIUM_USB,
	MUSIC_MEDIUM_DDR,
};

/**
 * @brief Mount the volume required by a music path.
 *
 * A previously failed unmount is retried before a new mount is attempted.
 * Mount failures roll back the FatFs volume registration and the disk
 * access reference acquired by this attempt. On success the caller must
 * call music_medium_release() even if opening or playing the path fails.
 *
 * @param path Path beginning with /SD:, /USB: or /DDR:.
 * @param[out] medium Mounted medium identifier on success.
 *
 * @retval 0 Volume mounted.
 * @retval -EINVAL Unsupported path prefix.
 * @retval -ENOTSUP Medium support not built in.
 * @retval -ENODEV USB mass storage device is not ready.
 * @return Other negative errors from fs_mount() or fs_unmount().
 */
int music_medium_prepare(const char *path, enum music_medium_id *medium);

/**
 * @brief Release a volume mounted by music_medium_prepare().
 *
 * A failed unmount keeps the volume marked mounted so a later prepare()
 * retries the detach.
 *
 * @param medium Medium identifier returned by music_medium_prepare().
 *
 * @retval 0 Released or nothing to release.
 * @return Negative error from fs_unmount().
 */
int music_medium_release(enum music_medium_id medium);

#endif /* MUSIC_MEDIUM_H_ */
