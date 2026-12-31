/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single-frame CSI capture and frame summary for the CSI example.
 */

#include <errno.h>

#include <zephyr/sys/printk.h>

#include "csi_app.h"

/* OV5640 exposure/AWB need a few frames after the sensor starts streaming. */
#define CSI_CAPTURE_FRAMES	8U

static uint32_t rgb565_luma(uint16_t pixel)
{
	uint32_t r = (pixel >> 11) & 0x1fU;
	uint32_t g = (pixel >> 5) & 0x3fU;
	uint32_t b = pixel & 0x1fU;

	/* Expand to 8-bit, then Rec.601 luma. */
	r = (r << 3) | (r >> 2);
	g = (g << 2) | (g >> 4);
	b = (b << 3) | (b >> 2);

	return (77U * r + 150U * g + 29U * b) >> 8;
}

static void report_frame(const struct video_format *fmt, const struct video_buffer *vbuf)
{
	const uint8_t *pixels = vbuf->buffer;
	uint32_t count = fmt->width * fmt->height;
	uint32_t sum = 0U;
	uint32_t min = 255U;
	uint32_t max = 0U;

	for (uint32_t i = 0U; i < count; i++) {
		uint32_t luma;

		if (fmt->pixelformat == VIDEO_PIX_FMT_YUYV) {
			/* Packed YUYV: Y is the first byte of every pair. */
			luma = pixels[2U * i];
		} else {
			/*
			 * OV5640 RGB565 (0x4300 = 0x6f) is little-endian on
			 * the 8-bit DVP bus, the byte order the display
			 * driver expects for SUNIV_DISPLAY_FMT_RGB565.
			 */
			uint16_t pixel = (uint16_t)pixels[2U * i] |
					 ((uint16_t)pixels[2U * i + 1U] << 8);

			luma = rgb565_luma(pixel);
		}

		sum += luma;
		min = MIN(min, luma);
		max = MAX(max, luma);
	}

	printk("CSI frame: %ux%u %s pitch %u, %u bytes\n", fmt->width, fmt->height,
	       VIDEO_FOURCC_TO_STR(fmt->pixelformat), fmt->pitch, vbuf->bytesused);
	printk("luma: mean %u, min %u, max %u over %u pixels\n",
	       count != 0U ? sum / count : 0U, min, max, count);

	/* Keep each line in one log record so shell redraws cannot split it. */
	char samples[16 * 3 + 1] = {0};

	for (uint32_t i = 0U; i < 16U && i < vbuf->bytesused; i++) {
		snprintk(&samples[3 * i], 4, " %02x", pixels[i]);
	}
	printk("first bytes:%s\n", samples);

	/* Sample the centres of eight equal-width columns in the first row. */
	for (uint32_t i = 0U; i < 8U; i++) {
		uint32_t x = (fmt->width * (2U * i + 1U)) / 16U;
		uint32_t off = 2U * x;

		snprintk(&samples[5 * i], 6, " %02x%02x", pixels[off], pixels[off + 1U]);
	}
	printk("bar samples:%s\n", samples);
}

int csi_configure_format(const struct device *csi, struct video_format *fmt)
{
	struct video_control pattern = {.id = VIDEO_CID_TEST_PATTERN};
	struct video_format current = {.type = VIDEO_BUF_TYPE_OUTPUT};
	int ret = video_get_ctrl(csi, &pattern);

	if (ret == -ENOTSUP || (!ret && !pattern.val)) {
		return video_set_format(csi, fmt);
	}
	if (ret) {
		return ret;
	}

	/* On OV5640, leaving the test generator on across a size change can
	 * produce solid black frames even though the output size is correct.
	 */
	ret = video_get_format(csi, &current);
	if (!ret && current.width == fmt->width && current.height == fmt->height) {
		return video_set_format(csi, fmt);
	}

	struct video_control off = {.id = VIDEO_CID_TEST_PATTERN, .val = 0};

	ret = video_set_ctrl(csi, &off);
	if (ret) {
		return ret;
	}
	ret = video_set_format(csi, fmt);

	/* Restore the pattern even when the sensor rejected the new size. */
	int restore = video_set_ctrl(csi, &pattern);

	return restore ? restore : ret;
}

static int capture_locked(uint32_t pixelformat, uint32_t width, uint32_t height)
{
	const struct device *csi = csi_video_dev();
	struct video_format fmt = {
		.type = VIDEO_BUF_TYPE_OUTPUT,
		.pixelformat = pixelformat,
		.width = width,
		.height = height,
	};
	struct video_buffer *vbuf = NULL;
	size_t alloc_size;
	int ret;

	if (!csi_available()) {
		printk("CSI is not enabled; build with a camera board overlay\n");
		return -ENODEV;
	}

	if (preview_running()) {
		return -EBUSY;
	}

	ret = csi_configure_format(csi, &fmt);
	if (ret < 0) {
		printk("video_set_format(%s %ux%u) failed (%d)\n",
		       VIDEO_FOURCC_TO_STR(pixelformat), width, height, ret);
		return ret;
	}

	alloc_size = ROUND_UP(fmt.size, CSI_BUF_ALIGN);
	vbuf = video_buffer_aligned_alloc(alloc_size, CSI_BUF_ALIGN, K_NO_WAIT);
	if (vbuf == NULL) {
		printk("no video buffer (%u bytes)\n", (uint32_t)alloc_size);
		return -ENOMEM;
	}

	/*
	 * Keep the sensor streaming while capturing several frames: the first
	 * frame after power-up is taken before auto exposure and white
	 * balance settle.  Only the last frame is reported.
	 */
	for (uint32_t frame = 0U; frame < CSI_CAPTURE_FRAMES; frame++) {
		vbuf->type = VIDEO_BUF_TYPE_OUTPUT;
		ret = video_enqueue(csi, vbuf);
		if (ret) {
			break;
		}
		vbuf = NULL;
		ret = video_stream_start(csi, VIDEO_BUF_TYPE_OUTPUT);
		if (!ret) {
			ret = video_dequeue(csi, &vbuf, K_MSEC(CSI_FRAME_TIMEOUT_MS));
		}
		if (ret) {
			break;
		}
		if (vbuf->bytesused != fmt.size) {
			ret = -EIO;
			break;
		}
	}

	int stop = video_stream_stop(csi, VIDEO_BUF_TYPE_OUTPUT);

	if (!ret) {
		printk("captured %u frames\n", CSI_CAPTURE_FRAMES);
		report_frame(&fmt, vbuf);
	}
	if (vbuf) {
		(void)video_buffer_release(vbuf);
	}
	while (!video_dequeue(csi, &vbuf, K_NO_WAIT)) {
		(void)video_buffer_release(vbuf);
	}
	return ret ? ret : stop;
}

int capture_frame(uint32_t pixelformat, uint32_t width, uint32_t height)
{
	if (k_mutex_lock(&csi_control, K_NO_WAIT)) {
		return -EBUSY;
	}
	int ret = capture_locked(pixelformat, width, height);

	k_mutex_unlock(&csi_control);
	return ret;
}
