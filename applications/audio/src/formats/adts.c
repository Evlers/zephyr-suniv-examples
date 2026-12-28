/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include "aac_internal.h"

int adts_next(struct aac_file *stream, struct audio_input *in)
{
	uint8_t h[7];
	uint64_t offset = stream->adts.offset;
	uint64_t left = in->size - offset;

	if (!left) {
		return 0;
	}
	if (left < sizeof(h)) {
		return -EBADMSG;
	}
	int rc = audio_read_at(in, offset, h, sizeof(h));

	if (rc) {
		return rc;
	}
	if (h[0] != 0xff || (h[1] & 0xf6) != 0xf0) {
		return -EBADMSG;
	}

	/* A single raw_data_block follows the fixed and variable headers.
	 * Skip the optional two-byte CRC without treating it as AAC payload.
	 */
	size_t header = (h[1] & 1U) ? 7U : 9U;
	size_t total = ((h[3] & 3U) << 11) | (h[4] << 3) | (h[5] >> 5);
	uint8_t index = (h[2] >> 2) & 15U;
	uint8_t channels = ((h[2] & 1U) << 2) | (h[3] >> 6);

	if (index >= 13 || total <= header || total > left) {
		return -EBADMSG;
	}
	if ((h[2] >> 6) != 1 || (h[6] & 3U) || channels < 1 || channels > 2) {
		return -ENOTSUP;
	}

	/* Convert AAC-LC profile, sampling index and channel configuration to
	 * AudioSpecificConfig so both containers use the same raw AU decoder.
	 */
	uint8_t asc[2] = {0x10U | (index >> 1), ((index & 1U) << 7) | (channels << 3)};

	if (offset == in->start) {
		rc = aac_decoder_configure(&stream->decoder, asc, sizeof(asc));
		if (rc) {
			return rc;
		}
		memcpy(stream->adts.config, asc, sizeof(asc));
	} else if (memcmp(stream->adts.config, asc, sizeof(asc))) {
		return -ENOTSUP;
	}
	rc = audio_read_at(in, offset + header, stream->packet, total - header);
	if (rc) {
		return rc;
	}
	stream->adts.offset += total;
	return aac_unpack(stream, total - header);
}
