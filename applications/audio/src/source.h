/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_SOURCE_H_
#define AUDIO_SOURCE_H_

#include <stdbool.h>
#include <stdint.h>

#include "media_volume.h"
#include "wav.h"

/* Owned by the playback worker from open through close. */
struct audio_source {
	struct fs_file_t file;
	enum media_volume_id volume;
	struct wav_info format;
	uint32_t remaining;
	uint32_t loops;
	uint64_t bytes;
	bool loop;
};

/**
 * @brief Prepare optional DDR storage before starting the volume manager.
 *
 * @retval 0 Storage initialized.
 * @retval -EFBIG The DDR image exceeds its reserved region.
 * @return Other negative volume manager error.
 */
int audio_storage_init(void);

/**
 * @brief Pin a volume, open a WAV file and position it at the PCM data.
 *
 * @param[out] source Reader to initialize. Close it once on success.
 * @param path Absolute path on a managed volume.
 * @param loop True to rewind at the end of the data chunk.
 *
 * @retval 0 Reader ready.
 * @return Negative volume, filesystem or WAV format error.
 */
int audio_source_open(struct audio_source *source, const char *path, bool loop);

/**
 * @brief Read one PCM block and pad a short final block with zeros.
 *
 * @param[in,out] source Open reader and payload counters.
 * @param[out] block Destination PCM buffer.
 * @param size Block capacity in bytes, aligned to a complete PCM frame.
 * @param[out] last True when this block ends non-looping playback.
 *
 * @retval 0 One block is ready.
 * @retval -ENODATA No more blocks remain in a non-looping stream.
 * @retval -EIO The file ended before its declared payload.
 * @return Other negative filesystem error.
 */
int audio_source_read(struct audio_source *source, uint8_t *block, size_t size, bool *last);

/**
 * @brief Close the file and release its volume even if closing fails.
 *
 * @param[in,out] source Reader returned by audio_source_open().
 *
 * @retval 0 File closed.
 * @return Negative filesystem error.
 */
int audio_source_close(struct audio_source *source);

#endif /* AUDIO_SOURCE_H_ */
