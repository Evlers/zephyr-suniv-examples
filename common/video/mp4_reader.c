/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bounded asynchronous MP4 access unit reader.
 */

#include <errno.h>
#include <string.h>

#include "mp4_reader.h"

#define SLOT_COUNT 3U

static K_THREAD_STACK_DEFINE(stack, 4096);
static struct k_thread producer;
static struct k_sem available_slots, ready;
static atomic_t stopping;
static atomic_t *cancelled;
static union mp4_workspace *demux;
static struct fs_file_t *input_file;
static uint64_t file_position;
static uint32_t first_sample, end_sample;
static unsigned int track_id, consumer;
static bool active;
static uint8_t data[SLOT_COUNT][MP4_SAMPLE_BYTES] __aligned(32) __noinit;
static struct {
	struct mp4_packet packet;
	int result;
} slots[SLOT_COUNT];

static uint64_t file_size;
static uint8_t cache[16384] __aligned(32) __noinit;
static uint64_t cached;
static size_t available;

static int read_at(void *ctx, uint64_t pos, void *dst, size_t len)
{
	struct fs_file_t *file = ctx;

	if (atomic_get(&stopping) || (cancelled && atomic_get(cancelled))) {
		return -ECANCELED;
	}
	if (pos > file_size || len > file_size - pos || (off_t)pos < 0 ||
	    (uint64_t)(off_t)pos != pos) {
		return -EOVERFLOW;
	}
	if (pos != file_position) {
		int rc = fs_seek(file, (off_t)pos, FS_SEEK_SET);

		if (rc) {
			file_position = UINT64_MAX;
			return rc;
		}
		file_position = pos;
	}
	while (len) {
		if (atomic_get(&stopping) || (cancelled && atomic_get(cancelled))) {
			file_position = UINT64_MAX;
			return -ECANCELED;
		}
		ssize_t n = fs_read(file, dst, len);

		if (n <= 0) {
			file_position = UINT64_MAX;
			return n < 0 ? n : -EIO;
		}
		file_position += n;
		dst = (uint8_t *)dst + n;
		len -= n;
	}
	return 0;
}

/* Index misses must not evict sequential media read-ahead. */
static int load_sample(const struct mp4_sample *sample, uint8_t *dst)
{
	uint64_t pos = sample->offset;
	size_t left = sample->size;
	if (left > MP4_SAMPLE_BYTES) {
		return -EMSGSIZE;
	}
	while (left) {
		if (pos < cached || pos - cached >= available) {
			/* Keep sequential transfers sector-aligned even when an
			 * interleaved audio packet precedes the first video sample.
			 */
			uint64_t base = pos & ~UINT64_C(511);
			size_t n = MIN(file_size - base, sizeof(cache));
			int rc = read_at(input_file, base, cache, n);
			if (rc) {
				return rc;
			}
			cached = base;
			available = n;
		}
		size_t skip = pos - cached;
		size_t take = MIN(left, available - skip);
		memcpy(dst, cache + skip, take);
		dst += take;
		left -= take;
		pos += take;
	}
	return 0;
}

int mp4_reader_open(union mp4_workspace *work, struct fs_file_t *file, uint64_t size,
		    atomic_t *cancel)
{
	if (!work || !file) {
		return -EINVAL;
	}
	demux = work;
	input_file = file;
	file_size = size;
	file_position = UINT64_MAX;
	available = 0;
	cancelled = cancel;
	atomic_clear(&stopping);
	return mp4_open(work, read_at, file, size);
}

static void read_ahead(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	unsigned int i = 0;

	for (uint32_t index = first_sample; index < end_sample; ++index) {
		k_sem_take(&available_slots, K_FOREVER);
		if (atomic_get(&stopping)) {
			break;
		}
		struct mp4_packet *packet = &slots[i].packet;
		uint32_t before = k_cycle_get_32();
		int rc = mp4_sample_get(demux, track_id, index, &packet->sample);

		packet->index_us = k_cyc_to_us_floor32(k_cycle_get_32() - before);
		packet->pages = mp4_page_reads(demux);
		packet->data = data[i];
		if (!rc) {
			before = k_cycle_get_32();
			rc = load_sample(&packet->sample, data[i]);
			packet->read_us = k_cyc_to_us_floor32(k_cycle_get_32() - before);
		}
		slots[i].result = rc;
		k_sem_give(&ready);
		if (rc) {
			break;
		}
		i = (i + 1U) % SLOT_COUNT;
	}
}

void mp4_reader_start(unsigned int track, uint32_t first, uint32_t end)
{
	track_id = track;
	first_sample = first;
	end_sample = end;
	consumer = 0;
	active = true;
	atomic_clear(&stopping);
	k_sem_init(&available_slots, SLOT_COUNT, SLOT_COUNT);
	k_sem_init(&ready, 0, SLOT_COUNT);
	int priority =
		MIN(k_thread_priority_get(k_current_get()) + 1, CONFIG_NUM_PREEMPT_PRIORITIES - 1);
	k_thread_create(&producer, stack, K_THREAD_STACK_SIZEOF(stack), read_ahead, NULL, NULL,
			NULL, priority, 0, K_NO_WAIT);
}

int mp4_reader_next(const struct mp4_packet **packet)
{
	if (!packet) {
		return -EINVAL;
	}
	while (k_sem_take(&ready, K_MSEC(20)) != 0) {
		if (cancelled && atomic_get(cancelled)) {
			return -ECANCELED;
		}
	}
	*packet = &slots[consumer].packet;
	return slots[consumer].result;
}

void mp4_reader_release(void)
{
	consumer = (consumer + 1U) % SLOT_COUNT;
	k_sem_give(&available_slots);
}

void mp4_reader_stop(void)
{
	if (active) {
		atomic_set(&stopping, 1);
		k_sem_give(&available_slots);
		k_thread_join(&producer, K_FOREVER);
		/* A cancelled partial transfer may have replaced a cache page. */
		available = 0;
		file_position = UINT64_MAX;
		atomic_clear(&stopping);
		active = false;
	}
}
