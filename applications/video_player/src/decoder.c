/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * AVC playback through the Zephyr video buffer queues.
 */

#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/drivers/video/suniv_ve_video.h>
#include "mp4_reader.h"
#include "player.h"

#define IN       VIDEO_BUF_TYPE_INPUT
#define OUT      VIDEO_BUF_TYPE_OUTPUT
#define SURFACES CONFIG_VIDEO_SUNIV_M2M_SURFACES

BUILD_ASSERT(CONFIG_VIDEO_BUFFER_POOL_NUM_MAX >= SURFACES + 1U);
BUILD_ASSERT(SURFACES == 2U);

static const struct device *const codec = DEVICE_DT_GET(DT_NODELABEL(ve_video));
/* Two parameter sets with four-byte NAL lengths. Frame payload stays
 * in the aligned read-ahead slot until the INPUT completion is dequeued.
 */
static uint8_t input[2U * (1024U + 4U)] __aligned(32);
static struct suniv_video_surface images[SURFACES];
static struct video_buffer *src, *dst[SURFACES];
static bool active, draining;
static uint8_t length_size;
static uint32_t submitted, outstanding;

/* A 32-bit queue timestamp identifies an outstanding 64-bit media PTS.
 * Lookup by token, not token modulo the table size: a reference picture
 * can remain pending while many intervening pictures are displayed.
 */
static struct {
	bool valid;
	uint32_t token;
	int64_t pts;
} stamps[18];

static int pull(enum video_buf_type type, struct video_buffer **buf)
{
	struct video_buffer query = {.type = type};
	struct video_buffer *b = &query;
	int rc = video_dequeue(codec, &b, K_NO_WAIT);
	if (!rc) {
		*buf = b;
	}
	return rc;
}

static int result(const struct video_buffer *b)
{
	const struct suniv_video_result *r = b->driver_data;
	return r ? r->status : -EIO;
}

static int send(uint8_t *data, size_t capacity, size_t bytes, uint32_t token, uint8_t *discarded)
{
	struct video_buffer *b;
	int rc;

	src = video_import_buffer(data, capacity);
	if (!src) {
		return -ENOMEM;
	}
	src->type = IN;
	src->bytesused = bytes;
	src->timestamp = token;
	rc = video_enqueue(codec, src);
	if (!rc) {
		rc = pull(IN, &b);
		if (rc || b != src) {
			/* The stop path must reclaim the queued slot before reuse. */
			return rc ? rc : -EIO;
		}
		rc = result(b);
		if (!rc && discarded) {
			const struct suniv_video_result *r = b->driver_data;

			*discarded = r->discarded;
		}
	}
	int release = video_buffer_release(src);

	src = NULL;
	return rc ? rc : release;
}

int decoder_close(void)
{
	if (active) {
		int rc = video_stream_stop(codec, IN);
		if (rc) {
			return rc;
		}
		for (int k = 0; k < 2; k++) {
			struct video_buffer *b;
			do {
				rc = pull(k ? OUT : IN, &b);
			} while (!rc);
			if (rc != -ECANCELED && rc != -EAGAIN && rc != -ENODATA) {
				return rc;
			}
		}
		active = false;
	}
	if (src) {
		video_buffer_release(src);
		src = NULL;
	}
	for (size_t i = 0; i < SURFACES; i++) {
		if (dst[i]) {
			video_buffer_release(dst[i]);
			dst[i] = NULL;
		}
	}
	return 0;
}

static int configure(const struct mp4_track *track)
{
	struct video_format fmt = {.type = IN,
				   .pixelformat = VIDEO_PIX_FMT_H264_NO_SC,
				   .width = track->width,
				   .height = track->height,
				   .size = MP4_SAMPLE_BYTES};
	int rc = video_set_format(codec, &fmt);
	if (rc) {
		return rc;
	}
	fmt = (struct video_format){.type = OUT,
				    .pixelformat = SUNIV_VIDEO_PIX_FMT_MB32_REF,
				    .width = track->width,
				    .height = track->height};
	rc = video_set_format(codec, &fmt);
	if (rc) {
		return rc;
	}
	if (fmt.size != sizeof(images[0])) {
		return -ENOTSUP;
	}
	for (size_t i = 0; i < SURFACES; i++) {
		dst[i] = video_import_buffer((uint8_t *)&images[i], sizeof(images[i]));
		if (!dst[i]) {
			return -ENOMEM;
		}
		dst[i]->type = OUT;
		active = true;
		rc = video_enqueue(codec, dst[i]);
		if (rc) {
			return rc;
		}
	}
	rc = video_stream_start(codec, IN);
	if (rc) {
		return rc;
	}
	sys_put_be32(track->sps_size, input);
	memcpy(input + 4, track->sps, track->sps_size);
	sys_put_be32(track->pps_size, input + 4 + track->sps_size);
	memcpy(input + 8 + track->sps_size, track->pps, track->pps_size);
	return send(input, sizeof(input), 8 + track->sps_size + track->pps_size, 0, NULL);
}

int decoder_open(const struct mp4_track *track)
{
	if (active || src) {
		return -EBUSY;
	}
	if (!device_is_ready(codec)) {
		return -ENODEV;
	}
	if (!track->sps || !track->pps || !track->sps_size || !track->pps_size ||
	    track->sps_size > 1024 || track->pps_size > 1024 || !track->width || !track->height ||
	    track->width > 1920 || track->height > 1088) {
		return -ENOTSUP;
	}
	length_size = track->nal_length_bytes;
	if (length_size != 1 && length_size != 2 && length_size != 4) {
		return -ENOTSUP;
	}
	draining = false;
	submitted = outstanding = 0;
	memset(stamps, 0, sizeof(stamps));
	int rc = configure(track);
	if (rc) {
		int cleanup = decoder_close();
		if (cleanup) {
			return cleanup;
		}
	}
	return rc;
}

/* Most MP4 tracks already store four-byte lengths. Validate the packet
 * without copying it. For short prefixes reserve all extra bytes up front,
 * then expand from left to right without overwriting unread payload.
 */
static int normalize(uint8_t *data, size_t bytes, size_t *size)
{
	size_t used = 0;
	size_t pos = 0;
	bool picture = false;

	if (bytes > MP4_SAMPLE_BYTES) {
		return -EMSGSIZE;
	}
	while (pos < bytes) {
		if (bytes - pos < length_size) {
			return -EBADMSG;
		}
		uint32_t len = length_size == 4   ? sys_get_be32(data + pos)
			       : length_size == 2 ? sys_get_be16(data + pos)
						  : data[pos];
		pos += length_size;
		if (!len || len > bytes - pos) {
			return -EBADMSG;
		}
		if (MP4_SAMPLE_BYTES - used < 4U || len > MP4_SAMPLE_BYTES - used - 4U) {
			return -EMSGSIZE;
		}
		uint8_t type = data[pos] & 31U;
		picture |= type == 1 || type == 5;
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
			uint32_t len = length_size == 2 ? sys_get_be16(data + from) : data[from];

			from += length_size;
			sys_put_be32(len, data + to);
			memmove(data + to + 4U, data + from, len);
			from += len;
			to += len + 4U;
		}
	}
	*size = used;
	return 0;
}

int decoder_submit(const struct mp4_packet *packet, uint8_t *discarded)
{
	*discarded = 0;
	if (!active || draining) {
		return -EPIPE;
	}
	if (!packet) {
		draining = true;
		return send(input, sizeof(input), 0, 0, NULL);
	}
	size_t bytes;
	int rc = normalize(packet->data, packet->sample.size, &bytes);
	if (rc) {
		return rc;
	}
	for (size_t i = 0; i < ARRAY_SIZE(stamps); i++) {
		if (stamps[i].valid) {
			continue;
		}
		rc = send(packet->data, MP4_SAMPLE_BYTES, bytes, submitted, discarded);
		if (rc) {
			return rc;
		}
		/* Each previous output was dequeued before this submission.
		 * Only timestamps still in the reorder queue can be discarded.
		 */
		if (*discarded) {
			if (*discarded != outstanding) {
				return -EBADMSG;
			}
			memset(stamps, 0, sizeof(stamps));
			outstanding = 0;
		}
		outstanding++;
		stamps[i].token = submitted++;
		stamps[i].pts = packet->sample.pts;
		stamps[i].valid = true;
		return 0;
	}
	return -EOVERFLOW;
}

int decoder_next(struct picture *pic)
{
	struct video_buffer *b;
	for (;;) {
		int rc = pull(OUT, &b);
		if (rc == -ENODATA && (!draining || outstanding)) {
			return -EBADMSG;
		}
		if (rc) {
			return rc;
		}
		rc = result(b);
		if (draining && rc == -ECANCELED) {
			continue;
		}
		if (rc) {
			return rc;
		}
		if (b->bytesused != sizeof(images[0])) {
			return -EIO;
		}
		const struct suniv_video_result *r = b->driver_data;
		const struct suniv_video_surface *surface = (const void *)b->buffer;
		for (size_t i = 0; i < ARRAY_SIZE(stamps); i++) {
			if (!stamps[i].valid || stamps[i].token != b->timestamp) {
				continue;
			}
			*pic = (struct picture){.lease = b,
						.y = surface->y,
						.uv = surface->uv,
						.pitch = surface->pitch,
						.full_range = r->full_range,
						.pts = stamps[i].pts};
			stamps[i].valid = false;
			outstanding--;
			return 0;
		}
		return -EBADMSG;
	}
}

int decoder_recycle(struct picture *pic)
{
	if (!pic->lease) {
		return 0;
	}
	int rc = video_enqueue(codec, pic->lease);
	/* Once the final output is ready, the queue rejects further buffers.
	 * Stop will retire this last descriptor after scanout detaches.
	 */
	if (rc && !(rc == -EPIPE && draining)) {
		return rc;
	}
	pic->lease = NULL;
	return 0;
}
