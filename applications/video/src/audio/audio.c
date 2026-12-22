/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Audio facade for the video player: stream decoding, codec output and
 * shared lifecycle/error state.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include "audio.h"
#include "audio_internal.h"
#include "audio_output.h"
#include "audio_stream.h"

#if VIDEO_AUDIO_DEVICE
static atomic_t audio_error_flag;
static atomic_t audio_stop_flag;
static atomic_t *cancel_flag;

bool audio_is_cancelled(void)
{
	return atomic_get(&audio_stop_flag) != 0 ||
	       (cancel_flag != NULL && atomic_get(cancel_flag) != 0);
}

void audio_note_error(int rc)
{
	if (rc != 0) {
		(void)atomic_cas(&audio_error_flag, 0, rc);
	}
	audio_stream_wake();
}

int audio_shared_error(void)
{
	return (int)atomic_get(&audio_error_flag);
}
#endif

bool audio_device_ready(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_device_ready();
#else
	return false;
#endif
}

int audio_validate_track(const struct mp4_track *track)
{
#if VIDEO_AUDIO_DEVICE
	if (!audio_device_ready()) {
		return -ENODEV;
	}
	return audio_stream_validate(track);
#else
	ARG_UNUSED(track);
	return -ENODEV;
#endif
}

int audio_start(const char *path, uint64_t file_size, unsigned int track_id,
		int64_t start_media_us, atomic_t *cancel)
{
#if !VIDEO_AUDIO_DEVICE
	ARG_UNUSED(path);
	ARG_UNUSED(file_size);
	ARG_UNUSED(track_id);
	ARG_UNUSED(start_media_us);
	ARG_UNUSED(cancel);
	return -ENODEV;
#else
	if (path == NULL || file_size == 0U) {
		return -EINVAL;
	}
	audio_stop();

	cancel_flag = cancel;
	atomic_clear(&audio_error_flag);
	atomic_clear(&audio_stop_flag);

	int rc = audio_stream_start(path, file_size, track_id, start_media_us);

	if (rc != 0) {
		goto fail;
	}
	struct audio_stream_info info;

	audio_stream_get_info(&info);
	rc = audio_output_configure(&info);
	if (rc != 0) {
		goto fail;
	}
	return 0;

fail:
	audio_stop();
	return rc;
#endif
}

int audio_wait_prefill(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_stream_wait_prefill();
#else
	return -ENODEV;
#endif
}

int audio_begin(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_begin();
#else
	return -ENODEV;
#endif
}

bool audio_active(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_active();
#else
	return false;
#endif
}

bool audio_finished(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_finished();
#else
	return false;
#endif
}

int64_t audio_elapsed_us(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_at(k_cycle_get_32());
#else
	return 0;
#endif
}

int64_t audio_at_cycle(uint32_t cycle)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_at(cycle);
#else
	ARG_UNUSED(cycle);
	return 0;
#endif
}

int audio_error(void)
{
#if VIDEO_AUDIO_DEVICE
	audio_output_check_progress();
	return audio_shared_error();
#else
	return 0;
#endif
}

void audio_set_paused(bool paused)
{
#if VIDEO_AUDIO_DEVICE
	audio_output_set_paused(paused);
#else
	ARG_UNUSED(paused);
#endif
}

bool audio_pause_settled(void)
{
#if VIDEO_AUDIO_DEVICE
	return audio_output_pause_settled();
#else
	return false;
#endif
}

void audio_commit_pause(void)
{
#if VIDEO_AUDIO_DEVICE
	audio_output_commit_pause();
#endif
}

void audio_resume(void)
{
#if VIDEO_AUDIO_DEVICE
	audio_output_resume();
#endif
}

void audio_get_stats(struct audio_stats *stats)
{
	if (stats == NULL) {
		return;
	}
	memset(stats, 0, sizeof(*stats));
#if VIDEO_AUDIO_DEVICE
	struct audio_stream_stats stream;
	struct audio_output_stats output;

	audio_stream_get_stats(&stream);
	audio_output_get_stats(&output);
	stats->sample_rate = stream.sample_rate;
	stats->channels = stream.channels;
	stats->aac_frames = stream.aac_frames;
	stats->dma_blocks = output.dma_blocks;
	stats->underruns = output.underruns;
	stats->decode_us = stream.decode_us;
	stats->duration_ms = stream.duration_ms;
	stats->active = output.active;
	stats->finished = output.finished;
	stats->error = audio_shared_error();
#endif
}

void audio_stop(void)
{
#if VIDEO_AUDIO_DEVICE
	atomic_set(&audio_stop_flag, 1);
	audio_output_stop();
	audio_stream_stop();
	cancel_flag = NULL;
	atomic_clear(&audio_error_flag);
	atomic_clear(&audio_stop_flag);
#endif
}
