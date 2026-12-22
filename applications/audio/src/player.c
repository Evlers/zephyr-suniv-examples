/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "player.h"
#include "source.h"

/* A request owns its path until the worker has released the file and volume.
 * Neither filesystem access nor DMA waits hold the player lock.
 */
static K_MUTEX_DEFINE(player_lock);
static K_SEM_DEFINE(request, 0, 1);
static K_CONDVAR_DEFINE(idle);
static struct audio_status current;
static bool repeat;

int audio_player_play(const char *path, bool loop)
{
	size_t len;

	if (path == NULL || (strncmp(path, "/SD:", 4U) != 0 &&
			     strncmp(path, "/USB:", 5U) != 0 &&
			     strncmp(path, "/DDR:", 5U) != 0)) {
		return -EINVAL;
	}
	len = strlen(path);

	if (len >= sizeof(current.path)) {
		return -ENAMETOOLONG;
	}

	k_mutex_lock(&player_lock, K_FOREVER);
	if (current.busy) {
		k_mutex_unlock(&player_lock);
		return -EBUSY;
	}
	pcm_output_reset();
	current = (struct audio_status){
		.busy = true,
		.last_result = current.last_result,
	};
	memcpy(current.path, path, len + 1U);
	repeat = loop;
	k_mutex_unlock(&player_lock);
	k_sem_give(&request);
	return 0;
}

int audio_player_stop(void)
{
	int ret = -EALREADY;

	k_mutex_lock(&player_lock, K_FOREVER);
	if (current.busy) {
		pcm_output_cancel();
		ret = k_condvar_wait(&idle, &player_lock, K_SECONDS(3));
	}
	k_mutex_unlock(&player_lock);
	return ret;
}

void audio_player_status(struct audio_status *status)
{
	k_mutex_lock(&player_lock, K_FOREVER);
	*status = current;
	pcm_output_get_stats(&status->output);
	k_mutex_unlock(&player_lock);
}

static int fill_block(void *context, uint8_t *block, size_t size, bool *last)
{
	struct audio_source *source = context;
	int ret = audio_source_read(source, block, size, last);

	k_mutex_lock(&player_lock, K_FOREVER);
	current.bytes = source->bytes;
	current.loops = source->loops;
	if (ret != 0) {
		current.read_errors++;
	}
	k_mutex_unlock(&player_lock);
	return ret;
}

static int play_file(const char *path, bool loop)
{
	struct audio_source source;
	const struct wav_info *fmt = &source.format;
	uint32_t duration_ms;
	int close_ret;
	int ret = audio_source_open(&source, path, loop);

	if (ret != 0) {
		return ret;
	}

	duration_ms = (uint64_t)fmt->data_size * 1000U /
		      ((uint64_t)fmt->sample_rate * fmt->block_align);
	k_mutex_lock(&player_lock, K_FOREVER);
	current.sample_rate = fmt->sample_rate;
	current.channels = fmt->channels;
	current.duration_ms = duration_ms;
	k_mutex_unlock(&player_lock);
	printk("audio: %s: %u Hz %s 16-bit, %u ms%s\n", path, fmt->sample_rate,
	       fmt->channels == 1U ? "mono" : "stereo", duration_ms, loop ? " (loop)" : "");

	ret = pcm_output_play(fmt->sample_rate, fmt->channels, fill_block, &source);
	close_ret = audio_source_close(&source);
	return ret != 0 ? ret : close_ret;
}

static void report_result(int ret)
{
	struct audio_status status;
	const struct pcm_output_stats *out = &status.output;

	audio_player_status(&status);
	if (ret != 0) {
		printk("audio: %s failed: %d (%lld ms, blocks=%u underruns=%u drops=%u "
		       "loops=%u read_errors=%u)\n", status.path, ret, (long long)out->elapsed_ms,
		       out->blocks, out->underruns, out->drops, status.loops, status.read_errors);
	} else {
		printk("audio: %s %s: %lld ms, blocks=%u underruns=%u drops=%u loops=%u "
		       "read_errors=%u\n", status.path, out->finished ? "done" : "stopped",
		       (long long)out->elapsed_ms, out->blocks, out->underruns, out->drops,
		       status.loops, status.read_errors);
	}
}

static void audio_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		int ret;

		k_sem_take(&request, K_FOREVER);
		ret = play_file(current.path, repeat);
		report_result(ret);

		k_mutex_lock(&player_lock, K_FOREVER);
		current.last_result = ret;
		current.busy = false;
		k_condvar_broadcast(&idle);
		k_mutex_unlock(&player_lock);
	}
}

K_THREAD_DEFINE(audio_worker_tid, 6144, audio_worker, NULL, NULL, NULL, 5, 0, 0);
