/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single in-flight presentation with an explicit completion fence.
 */

#include <errno.h>
#include <zephyr/kernel.h>
#include "audio.h"
#include "display.h"
#include "presenter.h"

static struct picture pending;
static struct display_result outcome;
static bool busy;

static void present(void)
{
	uint32_t begin = k_cycle_get_32();
	uint32_t period;

	outcome.error = screen_show(&pending);
	outcome.edge = screen_edge(&period);
	outcome.audio_us = audio_active() ? audio_at_cycle(outcome.edge) : -1;
	outcome.elapsed_us = k_cyc_to_us_floor32(k_cycle_get_32() - begin);
}

#ifdef CONFIG_VIDEO_PLAYER_PIPELINE
static K_SEM_DEFINE(start, 0, 1);
static K_SEM_DEFINE(done, 0, 1);
static bool queued;

static void worker(void *a, void *b, void *c)
{
	for (;;) {
		k_sem_take(&start, K_FOREVER);
		present();
		k_sem_give(&done);
	}
}

/* The decoder runs at priority 7. Start FE once VE is waiting for its IRQ.
 * The display worker never enters video queues or holds a playback lock.
 */
K_THREAD_DEFINE(presenter, 4096, worker, NULL, NULL, NULL, 8, 0, 0);
#endif

int present_submit(const struct picture *pic, bool parallel)
{
	if (busy) {
		return -EBUSY;
	}
	pending = *pic;
	busy = true;
#ifdef CONFIG_VIDEO_PLAYER_PIPELINE
	queued = parallel;
	if (queued) {
		k_sem_give(&start);
		return 0;
	}
#else
	ARG_UNUSED(parallel);
#endif
	present();
	return 0;
}

int present_collect(struct display_result *result)
{
	if (!busy) {
		return -ENODATA;
	}
#ifdef CONFIG_VIDEO_PLAYER_PIPELINE
	if (queued && k_sem_take(&done, K_SECONDS(2))) {
		/* Retain both the surface and output buffers until a later fence.
		 * Even an exceptional timeout must not allow reuse under active DMA.
		 */
		return -ETIMEDOUT;
	}
#endif
	busy = false;
	if (result) {
		*result = outcome;
	}
	return 0;
}
