/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bounded file read-ahead for the single MJPEG playback worker.
 */

#include <string.h>
#include <zephyr/kernel.h>

#include "mjpeg_prefetch.h"

#define SLOT_COUNT 4U

struct read_slot {
	uint8_t buf[MJPEG_CHUNK_SIZE] __aligned(32);
	int len;
	uint32_t us;
};

static struct read_slot slots[SLOT_COUNT];
static struct k_sem available;
static struct k_sem ready;
static K_THREAD_STACK_DEFINE(stack, 4096);
static struct k_thread producer;
static atomic_t stopping;

/* Only the consumer touches these fields. */
static bool active;
static size_t index_out;
static size_t offset;

static void read_ahead(void *file, void *unused1, void *unused2)
{
	ARG_UNUSED(unused1);
	ARG_UNUSED(unused2);

	for (size_t i = 0U; ; i = (i + 1U) % SLOT_COUNT) {
		struct read_slot *slot = &slots[i];
		uint32_t start;
		int len;

		k_sem_take(&available, K_FOREVER);
		if (atomic_get(&stopping)) {
			break;
		}
		start = k_cycle_get_32();
		len = fs_read(file, slot->buf, sizeof(slot->buf));
		slot->us = k_cyc_to_us_floor32(k_cycle_get_32() - start);
		slot->len = len;
		/* EOF and errors follow all preceding data in FIFO order. */
		k_sem_give(&ready);
		if (len <= 0) {
			break;
		}
	}
}

void mjpeg_prefetch_start(struct fs_file_t *file)
{
	index_out = 0U;
	offset = 0U;
	atomic_clear(&stopping);
	k_sem_init(&available, SLOT_COUNT, SLOT_COUNT);
	k_sem_init(&ready, 0, SLOT_COUNT);
	active = true;
	/* Run below playback so an I/O burst cannot delay a ready frame. */
	int priority = MIN(k_thread_priority_get(k_current_get()) + 1,
			   CONFIG_NUM_PREEMPT_PRIORITIES - 1);

	k_thread_create(&producer, stack, K_THREAD_STACK_SIZEOF(stack), read_ahead,
			file, NULL, NULL, priority, 0, K_NO_WAIT);
}

int mjpeg_prefetch_read(uint8_t *dst, size_t capacity, uint32_t *read_us)
{
	struct read_slot *slot = &slots[index_out];
	size_t n;

	/* A frame buffer close to its limit can take only part of a slot.
	 * Report its I/O time once and retain the rest until consumed.
	 */
	*read_us = UINT32_MAX;
	if (offset == 0U) {
		k_sem_take(&ready, K_FOREVER);
		*read_us = slot->us;
		if (slot->len <= 0) {
			return slot->len;
		}
	}
	n = MIN(capacity, (size_t)slot->len - offset);
	memcpy(dst, slot->buf + offset, n);
	offset += n;
	if (offset == (size_t)slot->len) {
		offset = 0U;
		index_out = (index_out + 1U) % SLOT_COUNT;
		k_sem_give(&available);
	}
	return (int)n;
}

void mjpeg_prefetch_stop(void)
{
	if (!active) {
		return;
	}
	/* Wake a producer blocked on a full ring. Let any in-flight disk
	 * operation finish before the caller reuses the file handle.
	 */
	atomic_set(&stopping, 1);
	k_sem_give(&available);
	k_thread_join(&producer, K_FOREVER);
	active = false;
}
