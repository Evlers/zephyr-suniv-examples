/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MP4 AVC sample NAL length normalization.
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include "avc_sample.h"

static uint32_t get_be16(const uint8_t *p)
{
	return (uint32_t)p[0] << 8 | p[1];
}

static uint32_t get_be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put_be32(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t)(value >> 24);
	p[1] = (uint8_t)(value >> 16);
	p[2] = (uint8_t)(value >> 8);
	p[3] = (uint8_t)value;
}

static uint32_t read_length(const uint8_t *p, uint8_t length_size)
{
	if (length_size == 4) {
		return get_be32(p);
	}
	return length_size == 2 ? get_be16(p) : p[0];
}

int avc_sample_normalize(uint8_t *data, size_t bytes, size_t capacity, uint8_t length_size,
			 size_t *out_size)
{
	size_t used = 0;
	size_t pos = 0;
	bool picture = false;

	if (!data || !out_size || !capacity ||
	    (length_size != 1 && length_size != 2 && length_size != 4)) {
		return -EINVAL;
	}
	if (bytes > capacity) {
		return -EMSGSIZE;
	}
	while (pos < bytes) {
		if (bytes - pos < length_size) {
			return -EBADMSG;
		}
		uint32_t len = read_length(data + pos, length_size);

		pos += length_size;
		if (!len || len > bytes - pos) {
			return -EBADMSG;
		}
		if (capacity - used < 4U || len > capacity - used - 4U) {
			return -EMSGSIZE;
		}
		uint8_t type = data[pos] & 31U;

		picture |= type == 1U || type == 5U;
		used += 4U + len;
		pos += len;
	}
	if (!picture) {
		return -EBADMSG;
	}
	if (length_size < 4) {
		size_t from = used - bytes;
		size_t to = 0;

		memmove(data + from, data, bytes);
		while (from < used) {
			uint32_t len = read_length(data + from, length_size);

			from += length_size;
			put_be32(data + to, len);
			memmove(data + to + 4U, data + from, len);
			from += len;
			to += len + 4U;
		}
	}
	*out_size = used;
	return 0;
}
