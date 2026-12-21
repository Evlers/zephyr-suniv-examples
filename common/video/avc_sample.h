/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MP4 AVC sample NAL length normalization.
 */

#ifndef VIDEO_AVC_SAMPLE_H_
#define VIDEO_AVC_SAMPLE_H_

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Rewrite one MP4 AVC sample to four-byte NAL length prefixes in place.
 *
 * The sample uses big-endian NAL length fields of the selected width and must
 * contain at least one coded slice NAL unit (type 1 or 5). Short length fields
 * are normalized in place by shifting the sample right to reserve room and then
 * expanding each NAL unit from left to right. The caller owns the buffer
 * exclusively and leaves it valid for @p capacity bytes.
 *
 * @param[in,out] data Writable sample buffer.
 * @param[in] bytes Valid input length in bytes.
 * @param[in] capacity Writable capacity of @p data in bytes.
 * @param[in] length_size Input NAL length field width: 1, 2 or 4 bytes.
 * @param[out] out_size Normalized sample length in bytes on success.
 *
 * @retval 0 Sample normalized in place.
 * @retval -EINVAL Invalid pointer, capacity or length field width.
 * @retval -EMSGSIZE Input or normalized sample exceeds @p capacity.
 * @retval -EBADMSG Truncated or zero NAL length, or no coded slice NAL unit.
 */
int avc_sample_normalize(uint8_t *data, size_t bytes, size_t capacity, uint8_t length_size,
			 size_t *out_size);

#endif /* VIDEO_AVC_SAMPLE_H_ */
