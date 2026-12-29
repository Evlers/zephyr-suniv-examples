/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "input.h"
#if defined(CONFIG_AUDIO_PLAYER_OGG)
#include "formats/ogg.h"
#endif
#include "pcm_output.h"

int audio_read_at(void *ctx, uint64_t offset, void *dst, size_t bytes)
{
	struct audio_input *in = ctx;
	uint8_t *p = dst;

	/* The extent was measured with fs_tell(), so all offsets fit off_t. */
	if (offset > in->size || bytes > in->size - offset) {
		return -EIO;
	}
	if (pcm_output_cancelled()) {
		return -ECANCELED;
	}
	if (offset != in->pos) {
		int rc = fs_seek(&in->file, (off_t)offset, FS_SEEK_SET);

		if (rc) {
			return rc;
		}
		in->pos = offset;
	}
	while (bytes) {
		ssize_t n = fs_read(&in->file, p, bytes);

		if (n <= 0) {
			return n < 0 ? (int)n : -EIO;
		}
		in->pos += n;
		p += n;
		bytes -= n;
	}
	return 0;
}

int audio_probe(struct audio_input *in, enum audio_format *format)
{
	uint8_t h[12];
	int rc = fs_seek(&in->file, 0, FS_SEEK_END);

	if (rc) {
		return rc;
	}
	off_t size = fs_tell(&in->file);

	if (size < 0) {
		return (int)size;
	}
	in->size = size;
	in->pos = size;
	in->start = 0;
	*format = AUDIO_UNKNOWN;

	/* MP3, ADTS and FLAC may start with ID3v2. Skip tag payloads without
	 * allocating or scanning them. An ID3v2.4 footer adds ten bytes.
	 */
	for (;;) {
		uint64_t left = in->size - in->start;
		size_t len = MIN(left, sizeof(h));

		if (len < 2) {
			return -EBADMSG;
		}
		rc = audio_read_at(in, in->start, h, len);
		if (rc) {
			return rc;
		}
		if (len >= 3 && !memcmp(h, "ID3", 3)) {
			if (len < 10 || h[3] < 2 || h[3] > 4 || h[4] == 0xff ||
			    ((h[6] | h[7] | h[8] | h[9]) & 0x80)) {
				return -EBADMSG;
			}
			uint32_t tag = ((uint32_t)h[6] << 21) | (h[7] << 14) |
				       (h[8] << 7) | h[9];

			tag += h[3] == 4 && (h[5] & 0x10) ? 20 : 10;
			if (tag > left) {
				return -EBADMSG;
			}
			in->start += tag;
			continue;
		}
		if (len >= 4 && !memcmp(h, "fLaC", 4)) {
			*format = AUDIO_FLAC;
#if defined(CONFIG_AUDIO_PLAYER_OGG)
		} else if (!in->start && len >= 4 && !memcmp(h, "OggS", 4)) {
			return ogg_file_probe(in, format);
#endif
		} else if (h[0] == 0xff && (h[1] & 0xf6) == 0xf0) {
			*format = AUDIO_ADTS;
		} else if (h[0] == 0xff && (h[1] & 0xe6) == 0xe2) {
			*format = AUDIO_MP3;
		} else if (!in->start && len == 12 && !memcmp(h, "RIFF", 4) &&
			   !memcmp(h + 8, "WAVE", 4)) {
			*format = AUDIO_WAV;
		} else if (!in->start && len >= 8 && !memcmp(h + 4, "ftyp", 4)) {
			*format = AUDIO_M4A;
		} else {
			return -ENOTSUP;
		}
		return 0;
	}
}
