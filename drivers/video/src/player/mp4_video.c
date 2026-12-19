/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * AVC access units, picture reordering and display write-back.
 */

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/drivers/video/suniv_ve_h264.h>
#include <zephyr/sys/crc.h>

#include "video_common.h"
#include "mp4_video.h"

/* Each entry is either a leased MB32 picture or an RGB address in the
 * unused tail of the same application arena. The front stays owned until
 * the display acknowledges its successor, including during pause and seek.
 */
struct video_buffer {
	struct suniv_ve_h264_frame frame;
	uint8_t *rgb;
};

static uint8_t arena[CONFIG_VIDEO_MP4_ARENA_MIB * 1024U * 1024U]
	__aligned(SUNIV_VE_H264_ALIGNMENT) __noinit;
static struct video_buffer buffers[MP4_OUTPUT_BUFFERS];
static struct suniv_ve_h264_nal slices[SUNIV_VE_H264_MAX_MB_ROWS];
static struct suniv_ve_h264 *decoder;
static struct suniv_ve_h264_info info;
static uint8_t length_bytes;
static unsigned int head, capacity;
static size_t rgb_bytes;
static uint16_t x, y, width, height;

/* Output can be delayed across several submissions. Keep timestamps for
 * outstanding pictures only, keyed by the driver's session decode index.
 */
static struct {
	uint32_t index;
	int64_t pts;
	bool valid;
} pending[32];
static uint32_t submitted;

int mp4_video_detach(void)
{
	const struct device *dev = video_display_dev();
	int rc = suniv_display_scaled_stop(dev);
	if (rc) {
		return rc;
	}
	rc = suniv_display_plane_configure(dev, 1, &(struct suniv_display_plane_cfg){0});
	if (rc) {
		return rc;
	}
	for (size_t i = 0; i < MP4_OUTPUT_BUFFERS; i++) {
		if (buffers[i].frame.y) {
			rc = suniv_ve_h264_release(decoder, &buffers[i].frame);
			if (rc) {
				return rc;
			}
			buffers[i].frame.y = NULL;
		}
	}
	return 0;
}

/* Continuous scanout reads the entire source every refresh. At strong
 * reductions prefer scaling once per decoded picture. A smaller decoder
 * slot count also leaves more room for reference pictures in the same arena.
 */
static int choose_output(struct suniv_ve_h264_config *cfg, enum mp4_mode mode)
{
	bool automatic = mode == MP4_PLAY && IS_ENABLED(CONFIG_VIDEO_MP4_AUTO_WRITEBACK);
	size_t pixels = (size_t)width * height;
	size_t bytes = ROUND_UP(pixels * 4U + 32U, 32U);
	bool prefer_wb = automatic && (size_t)info.width * info.height >= 8U * pixels;
	bool fits_wb = info.workspace_bytes <= sizeof(arena) &&
		       bytes <= (sizeof(arena) - info.workspace_bytes) / capacity;

	if (mode == MP4_CHECK || mode == MP4_WB ||
	    (mode == MP4_PLAY && IS_ENABLED(CONFIG_VIDEO_MP4_WRITEBACK)) ||
	    (prefer_wb && fits_wb)) {
		rgb_bytes = bytes;
		return fits_wb ? 0 : -ENOSPC;
	}

	struct suniv_ve_h264_info direct;
	int rc;

	cfg->output_buffers = MP4_OUTPUT_BUFFERS;
	rc = suniv_ve_h264_probe(cfg, &direct);
	if (!rc && direct.workspace_bytes <= sizeof(arena)) {
		rgb_bytes = 0;
		info = direct;
		return 0;
	}
	if (!automatic || !fits_wb || (rc && rc != -ENOTSUP)) {
		return rc ? rc : -ENOSPC;
	}
	cfg->output_buffers = 0;
	rgb_bytes = bytes;
	return 0;
}

int mp4_video_reset(const struct mp4_track *track, enum mp4_mode mode, bool *writeback)
{
	struct suniv_ve_h264_config cfg = {
		.sps = {track->sps, track->sps_size},
		.pps = {track->pps, track->pps_size},
		.max_slice_bytes = MP4_SAMPLE_BYTES,
	};
	/* A seek reinitializes the whole arena. Fence the old scanout first. */
	int rc = mp4_video_detach();

	if (rc) {
		return rc;
	}
	/* Probe the minimum slot count before trying direct scanout. */
	rc = suniv_ve_h264_probe(&cfg, &info);
	if (rc) {
		return rc;
	}
	if (track->width != info.width || track->height != info.height) {
		return -EBADMSG;
	}
	length_bytes = track->nal_length_bytes;
	video_fit_rect(info.width, info.height, &x, &y, &width, &height);
	capacity = mode == MP4_CHECK ? 1U : MP4_OUTPUT_BUFFERS;
	rc = choose_output(&cfg, mode);
	if (rc) {
		return rc;
	}
	*writeback = rgb_bytes != 0;
	memset(buffers, 0, sizeof(buffers));
	for (size_t i = 0; rgb_bytes && i < capacity; i++) {
		buffers[i].rgb = arena + sizeof(arena) - (i + 1U) * rgb_bytes;
	}
	head = 0;
	memset(pending, 0, sizeof(pending));
	submitted = 0;
	return suniv_ve_h264_init(video_ve_dev(), &cfg, arena, info.workspace_bytes, &decoder);
}

static int split_sample(const uint8_t *p, size_t bytes)
{
	unsigned int count = 0;
	while (bytes) {
		if (bytes < length_bytes) {
			return -EBADMSG;
		}
		uint32_t len = 0;
		for (unsigned int i = 0; i < length_bytes; ++i) {
			len = (len << 8) | *p++;
		}
		bytes -= length_bytes;
		if (!len || len > bytes || (*p & 0x80)) {
			return -EBADMSG;
		}
		unsigned int type = *p & 31;
		if (type == 1 || type == 5) {
			if (count == ARRAY_SIZE(slices)) {
				return -E2BIG;
			}
			slices[count++] = (struct suniv_ve_h264_nal){p, len};
		} else if (type != 6 && type != 9 && type != 12) {
			return -ENOTSUP;
		}
		bytes -= len;
		p += len;
	}
	if (!count || (!submitted && (slices[0].data[0] & 31) != 5)) {
		return -EBADMSG;
	}
	return count;
}

static int remember(int64_t pts)
{
	for (size_t i = 0; i < ARRAY_SIZE(pending); ++i) {
		if (!pending[i].valid) {
			pending[i].valid = true;
			pending[i].index = submitted++;
			pending[i].pts = pts;
			return 0;
		}
	}
	return -EOVERFLOW;
}

static struct suniv_display_frame source_frame(const struct suniv_ve_h264_frame *f)
{
	return (struct suniv_display_frame){
		.fmt = SUNIV_DISPLAY_FMT_NV12_TILED,
		.stride = {info.stride, info.stride},
		.width = info.width,
		.height = info.height,
		.data = {f->y, f->uv},
		.color_range =
			info.full_range ? SUNIV_DISPLAY_RANGE_FULL : SUNIV_DISPLAY_RANGE_LIMITED,
	};
}

int mp4_video_decode(const struct mp4_packet *packet, struct mp4_picture *picture)
{
	struct video_buffer *back = &buffers[head];
	struct suniv_ve_h264_frame f;
	int count = 0;
	int rc;

	picture->ready = false;
	picture->wb_us = 0;
	if (packet) {
		count = split_sample(packet->data, packet->sample.size);
		if (count < 0) {
			return count;
		}
	}
	rc = suniv_ve_h264_decode_ordered(decoder, count ? slices : NULL, count, &f);
	if (rc) {
		return rc;
	}
	if (f.y && !rgb_bytes) {
		back->frame = f;
	}
	picture->discarded = f.discarded;
	if (f.discarded) {
		/* The new IDR can itself be delayed. Keep its timestamp. */
		memset(pending, 0, sizeof(pending));
	}
	if (packet) {
		rc = remember(packet->sample.pts);
		if (rc) {
			return rc;
		}
	}
	if (!f.y) {
		return 0;
	}
	size_t i;
	for (i = 0; i < ARRAY_SIZE(pending); ++i) {
		if (pending[i].valid && pending[i].index == f.decode_index) {
			pending[i].valid = false;
			picture->pts = pending[i].pts;
			break;
		}
	}
	if (i == ARRAY_SIZE(pending)) {
		return -EBADMSG;
	}
	if (rgb_bytes) {
		struct suniv_display_frame src = source_frame(&f);
		uint32_t before = k_cycle_get_32();

		rc = suniv_display_writeback_scaled(video_display_dev(), &src, width, height,
						    back->rgb, rgb_bytes);
		picture->wb_us = k_cyc_to_us_floor32(k_cycle_get_32() - before);
		if (rc) {
			return rc;
		}
	}
	picture->ready = true;
	return 0;
}

int mp4_video_output(uint32_t *crc)
{
	struct video_buffer *next = &buffers[head];
	struct video_buffer *front = &buffers[(head + capacity - 1U) % capacity];
	const struct device *dev = video_display_dev();
	int rc = 0;

	if (!rgb_bytes) {
		struct suniv_display_frame src = source_frame(&next->frame);

		rc = suniv_display_present_scaled(dev, 1, &src, x, y, width, height);
		if (!rc && front->frame.y) {
			rc = suniv_ve_h264_release(decoder, &front->frame);
			if (!rc) {
				front->frame.y = NULL;
			}
		}
	} else if (crc) {
		*crc = crc32_ieee_update(*crc, next->rgb, (size_t)width * height * 4U);
	} else {
		const struct suniv_display_plane_cfg cfg = {
			.enable = true,
			.format = PIXEL_FORMAT_XRGB_8888,
			.framebuffer = next->rgb,
			.width = width,
			.height = height,
			.x = x,
			.y = y,
			.priority = 1,
			.global_alpha = 255,
		};
		rc = suniv_display_plane_configure(dev, 1, &cfg);
	}
	if (!rc) {
		head = (head + 1U) % capacity;
	}
	return rc;
}
