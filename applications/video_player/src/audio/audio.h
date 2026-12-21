/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Audio playback facade and A/V timing API for the video player.
 */

#ifndef VIDEO_PLAYER_AUDIO_H_
#define VIDEO_PLAYER_AUDIO_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/atomic.h>

struct mp4_track;

struct audio_stats {
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t aac_frames;
	uint32_t dma_blocks;
	uint32_t underruns;
	uint64_t decode_us;
	uint64_t duration_ms;
	bool active;
	bool finished;
	int error;
};

/** True when the board has a usable internal audio codec device. */
bool audio_device_ready(void);

/**
 * @brief Validate that a track is supported by the AAC decoder and codec DAC.
 *
 * @return 0, -ENODEV, -ENOTSUP, or another negative parse error.
 */
int audio_validate_track(const struct mp4_track *track);

/**
 * @brief Open the audio source, seek/prefill and prepare the codec.
 *
 * The audio worker runs asynchronously; call audio_wait_prefill() before
 * presenting the first video frame. audio_begin() starts the hardware clock
 * after the first frame is latched.
 *
 * @param path Source path (pinned again through the shared volume manager).
 * @param file_size Source file length in bytes.
 * @param track_id AAC track index in the MP4 file.
 * @param start_media_us Movie presentation time in microseconds to start at.
 * @param cancel Player cancellation flag.
 *
 * @return 0, or a negative errno.
 */
int audio_start(const char *path, uint64_t file_size, unsigned int track_id,
		int64_t start_media_us, atomic_t *cancel);

/** Wait until the worker has prefilled the PCM ring or stopped with an error. */
int audio_wait_prefill(void);

/**
 * @brief Start codec DMA after the first video frame has been latched.
 *
 * @retval 0 Success. Check audio_active() to see whether any PCM blocks exist
 *           (an audio track at/after its end can finish without starting DMA).
 * @return Negative errno on codec failure.
 */
int audio_begin(void);

/** True once audio DMA has started and not been stopped. */
bool audio_active(void);

/** True once all decoded PCM has been submitted and played out. */
bool audio_finished(void);

/** Current continuous playback media time in microseconds since segment start. */
int64_t audio_elapsed_us(void);

/** Latched audio error, or 0. */
int audio_error(void);

/** Notify the audio module that pause/resume was requested. */
void audio_set_paused(bool paused);

/** True when pause was requested and queued DMA blocks have drained. */
bool audio_pause_settled(void);

/**
 * @brief Commit a pause request after queued media DMA blocks have drained.
 *
 * The codec DMA continues with silence blocks so resume does not restart or
 * reinitialize the DAC. Call from the playback thread.
 */
void audio_commit_pause(void);

/** Switch the next audio block boundary back to PCM after a committed pause. */
void audio_resume(void);

void audio_get_stats(struct audio_stats *stats);

/** Stop DMA/worker, release the audio file and reset module state. */
void audio_stop(void);

#endif /* VIDEO_PLAYER_AUDIO_H_ */
