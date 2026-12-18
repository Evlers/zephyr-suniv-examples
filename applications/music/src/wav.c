/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal RIFF/WAVE PCM16 header parser for the music example.
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/fs/fs.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include "wav.h"

#define WAV_RIFF_HDR_SIZE 12U
#define WAV_CHUNK_HDR_SIZE 8U
#define WAV_MAX_CHUNKS 16U
#define WAV_FMT_MIN_SIZE 16U
#define WAV_FMT_EXT_SIZE 40U
#define WAV_FORMAT_PCM 0x0001U
#define WAV_FORMAT_EXTENSIBLE 0xfffeU

/* WAVEFORMATEXTENSIBLE KSDATAFORMAT_SUBTYPE_PCM GUID. */
static const uint8_t wav_pcm_subformat[16] = {
	0x01U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x10U, 0x00U,
	0x80U, 0x00U, 0x00U, 0xaaU, 0x00U, 0x38U, 0x9bU, 0x71U,
};

static int wav_read_exact(struct fs_file_t *file, void *buf, size_t len)
{
	uint8_t *p = buf;
	size_t got = 0U;

	while (got < len) {
		ssize_t n = fs_read(file, p + got, len - got);

		if (n < 0) {
			return (int)n;
		}
		if (n == 0) {
			return -EIO;
		}
		got += (size_t)n;
	}
	return 0;
}

int wav_parse(struct fs_file_t *file, struct wav_info *info)
{
	uint8_t hdr[WAV_RIFF_HDR_SIZE];
	uint8_t fmt[WAV_FMT_EXT_SIZE];
	uint16_t format = 0U;
	off_t file_size;
	bool have_fmt = false;
	bool have_data = false;
	int ret;

	memset(info, 0, sizeof(*info));

	ret = fs_seek(file, 0, FS_SEEK_END);
	if (ret < 0) {
		return ret;
	}
	file_size = fs_tell(file);
	if (file_size < 0) {
		return (int)file_size;
	}
	ret = fs_seek(file, 0, FS_SEEK_SET);
	if (ret < 0) {
		return ret;
	}
	ret = wav_read_exact(file, hdr, sizeof(hdr));
	if (ret != 0) {
		return ret;
	}
	if (memcmp(hdr, "RIFF", 4U) != 0 || memcmp(hdr + 8, "WAVE", 4U) != 0) {
		return -EINVAL;
	}

	for (uint32_t i = 0U; i < WAV_MAX_CHUNKS && !(have_fmt && have_data); i++) {
		uint8_t chunk[WAV_CHUNK_HDR_SIZE];
		off_t pos;
		uint64_t next;
		uint32_t size;

		ret = wav_read_exact(file, chunk, sizeof(chunk));
		if (ret != 0) {
			break;
		}
		size = sys_get_le32(chunk + 4U);
		pos = fs_tell(file);
		if (pos < 0) {
			return (int)pos;
		}
		/* Use a wide offset so malformed 32-bit chunk sizes cannot
		 * wrap and seek backwards on 32-bit off_t targets.
		 */
		next = (uint64_t)pos + (uint64_t)size + (uint64_t)(size & 1U);

		if (memcmp(chunk, "fmt ", 4U) == 0) {
			size_t take = MIN((size_t)size, sizeof(fmt));

			if (size < WAV_FMT_MIN_SIZE) {
				return -EINVAL;
			}
			/* Read only what the buffer and the chunk allow. */
			ret = wav_read_exact(file, fmt, take);
			if (ret != 0) {
				return ret;
			}
			format = sys_get_le16(fmt + 0U);
			info->channels = sys_get_le16(fmt + 2U);
			info->sample_rate = sys_get_le32(fmt + 4U);
			info->block_align = sys_get_le16(fmt + 12U);
			info->bits_per_sample = sys_get_le16(fmt + 14U);
			if (format == WAV_FORMAT_EXTENSIBLE) {
				/* Require the full PCM sub-format GUID. */
				format = (take >= WAV_FMT_EXT_SIZE &&
					  memcmp(fmt + 24U, wav_pcm_subformat,
						 sizeof(wav_pcm_subformat)) == 0) ?
					 WAV_FORMAT_PCM : 0U;
			}
			have_fmt = true;
		} else if (memcmp(chunk, "data", 4U) == 0) {
			if ((uint64_t)pos > UINT32_MAX) {
				return -ENOTSUP;
			}
			info->data_offset = (uint32_t)pos;
			info->data_size = size;
			have_data = true;
			if (have_fmt) {
				break;
			}
		}
		if (next > (uint64_t)file_size) {
			break;
		}
		ret = fs_seek(file, (off_t)next, FS_SEEK_SET);
		if (ret < 0) {
			return ret;
		}
	}

	if (!have_fmt || !have_data) {
		return -EINVAL;
	}
	if (format != WAV_FORMAT_PCM) {
		return -ENOTSUP;
	}
	if (info->channels < 1U || info->channels > 2U ||
	    info->bits_per_sample != 16U) {
		return -ENOTSUP;
	}

	info->block_align = (uint16_t)(info->channels * 2U);
	if (info->data_offset >= (uint32_t)file_size) {
		return -ENODATA;
	}
	if (info->data_size == 0xffffffffU) {
		info->data_size = (uint32_t)file_size - info->data_offset;
	} else if (info->data_size > (uint32_t)file_size - info->data_offset) {
		return -EIO;
	}
	/* Drop a trailing odd byte so every block stays sample aligned. */
	info->data_size -= info->data_size % info->block_align;
	if (info->data_size == 0U) {
		return -ENODATA;
	}
	if (info->sample_rate == 0U) {
		return -EINVAL;
	}

	return 0;
}

bool wav_rate_supported(uint32_t sample_rate)
{
	switch (sample_rate) {
	case 8000:
	case 11025:
	case 12000:
	case 16000:
	case 22050:
	case 24000:
	case 32000:
	case 44100:
	case 48000:
	case 88200:
	case 96000:
	case 176400:
	case 192000:
		return true;
	default:
		return false;
	}
}
