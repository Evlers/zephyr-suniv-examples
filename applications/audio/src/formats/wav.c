/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include "wav.h"

int wav_read_exact(struct fs_file_t *file, void *buf, size_t len)
{
	uint8_t *p = buf;

	while (len) {
		ssize_t n = fs_read(file, p, len);

		if (n <= 0) {
			return n < 0 ? (int)n : -EIO;
		}
		p += n;
		len -= n;
	}
	return 0;
}

/* Validate the 64-bit offset before narrowing it to off_t. */
static int seek_to(struct fs_file_t *file, uint64_t offset)
{
	off_t pos = (off_t)offset;

	if (pos < 0 || (uint64_t)pos != offset) {
		return -EOVERFLOW;
	}
	return fs_seek(file, pos, FS_SEEK_SET);
}

static int read_at(void *ctx, uint64_t offset, void *dst, size_t bytes)
{
	struct fs_file_t *file = ctx;
	int rc = seek_to(file, offset);

	return rc ? rc : wav_read_exact(file, dst, bytes);
}

int wav_file_start(struct fs_file_t *file, struct wav_info *info)
{
	int rc = fs_seek(file, 0, FS_SEEK_END);

	if (rc) {
		return rc;
	}
	off_t size = fs_tell(file);

	if (size < 0) {
		return (int)size;
	}
	rc = wav_parse(info, read_at, file, (uint64_t)size);
	return rc ? rc : seek_to(file, info->data_offset);
}
