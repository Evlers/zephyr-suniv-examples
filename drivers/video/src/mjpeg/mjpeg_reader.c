/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MJPEG stream and file reader for the video application.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>

#include "mjpeg_prefetch.h"
#include "mjpeg_reader.h"
#include "mjpeg_streams.h"

int mjpeg_reader_open(struct mjpeg_reader *reader,
		      const struct mjpeg_job *job,
		      struct mjpeg_stats *stats)
{
	memset(reader, 0, sizeof(*reader));
	reader->source = job->source;
	reader->stats = stats;

	if (job->source == MJ_SRC_EMBEDDED) {
		if (job->stream_index >= mjpeg_test_stream_count) {
			return -EINVAL;
		}
		reader->mem = mjpeg_test_streams[job->stream_index].data;
		reader->mem_size = mjpeg_test_streams[job->stream_index].size;
		reader->mem_pos = 0U;
		return 0;
	}

#if defined(CONFIG_FILE_SYSTEM)
	int ret = video_file_open(&reader->input, job->path);

	if (ret != 0) {
		return ret;
	}
	mjpeg_prefetch_start(&reader->input.file);
	return 0;
#else
	return -ENOTSUP;
#endif
}

int mjpeg_reader_read(struct mjpeg_reader *reader, uint8_t *dst,
		      size_t max_len)
{
	if (max_len == 0U) {
		return 0;
	}
	if (reader->source == MJ_SRC_EMBEDDED) {
		size_t n = reader->mem_size - reader->mem_pos;

		if (n > max_len) {
			n = max_len;
		}
		if (n > 0U) {
			memcpy(dst, reader->mem + reader->mem_pos, n);
			reader->mem_pos += n;
		}
		return (int)n;
	}
#if defined(CONFIG_FILE_SYSTEM)
	if (!reader->input.file_open) {
		return -EBADF;
	}
	{
		uint32_t read_us;
		int ret = mjpeg_prefetch_read(dst, max_len, &read_us);

		mjpeg_stats_add_read(reader->stats,
				     ret > 0 ? (uint64_t)ret : 0U,
				     read_us == UINT32_MAX ? 0U : read_us,
				     read_us != UINT32_MAX);
		if (ret < 0) {
			return (int)ret;
		}
		return (int)ret;
	}
#else
	return -ENOTSUP;
#endif
}

int mjpeg_reader_rewind(struct mjpeg_reader *reader)
{
	if (reader->source == MJ_SRC_EMBEDDED) {
		reader->mem_pos = 0U;
		return 0;
	}
#if defined(CONFIG_FILE_SYSTEM)
	if (!reader->input.file_open) {
		return -EBADF;
	}
	{
		int ret;

		mjpeg_prefetch_stop();
		ret = fs_seek(&reader->input.file, 0, FS_SEEK_SET);
		if (ret == 0) {
			mjpeg_prefetch_start(&reader->input.file);
		}
		return ret;
	}
#else
	return -ENOTSUP;
#endif
}

int mjpeg_reader_close(struct mjpeg_reader *reader)
{
#if defined(CONFIG_FILE_SYSTEM)
	if (reader->input.file_open) {
		mjpeg_prefetch_stop();
	}
	return video_file_close(&reader->input);
#else
	ARG_UNUSED(reader);
	return 0;
#endif
}
