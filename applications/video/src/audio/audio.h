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

/**
 * @brief Check whether the playback codec is ready.
 *
 * @retval true The codec is available for playback.
 * @retval false The codec is unavailable.
 */
bool audio_device_ready(void);

/**
 * @brief Check the track timing and AAC-LC configuration.
 *
 * Validation configures the shared decoder. Call before starting the audio worker.
 *
 * @param track MP4 audio track to validate.
 *
 * @retval 0 The track is supported.
 * @retval -ENODEV The codec is unavailable.
 * @retval -ENOTSUP The audio format is unsupported.
 * @return Other negative errno values from track validation or decoder setup.
 */
int audio_validate_track(const struct mp4_track *track);

/**
 * @brief Prepare playback and start asynchronous PCM prefill.
 *
 * Call audio_wait_prefill() before starting DMA with audio_begin().
 *
 * @param path Absolute path to the MP4 file.
 * @param file_size Source length in bytes.
 * @param track_id Zero-based index of the AAC track.
 * @param start_media_us Start time on the movie timeline in microseconds.
 * @param cancel Optional cancellation flag that must remain valid until audio_stop().
 *
 * @retval 0 The worker has started and the codec is configured.
 * @retval -ENODEV Audio support is unavailable.
 * @retval -EINVAL The path is NULL, the length is zero or the track is invalid.
 * @return Other negative errno values from stream or codec setup.
 */
int audio_start(const char *path, uint64_t file_size, unsigned int track_id,
		int64_t start_media_us, atomic_t *cancel);

/**
 * @brief Wait until the PCM ring is full or the audio track ends.
 *
 * @retval 0 Prefill is complete or the producer reached the end of the track.
 * @retval -ECANCELED Playback was cancelled.
 * @retval -ENODEV Audio support is unavailable.
 * @return Other negative errno values from the audio worker.
 */
int audio_wait_prefill(void);

/**
 * @brief Start the audio clock for the selected segment.
 *
 * Wait for prefill before calling this function.
 *
 * @retval 0 Output started or the segment contains no remaining PCM.
 * @retval -ECANCELED Playback was cancelled.
 * @retval -EINVAL Output is unconfigured or already active.
 * @retval -ENODEV Audio support is unavailable.
 * @return Other negative errno values from the decoder or codec.
 */
int audio_begin(void);

/**
 * @brief Check whether the current segment started audio DMA.
 *
 * @retval true DMA started and the output has not been stopped.
 * @retval false No audio clock is active.
 */
bool audio_active(void);

/**
 * @brief Check whether the audio segment has drained.
 *
 * @retval true The segment had no PCM or its final DMA block completed.
 * @retval false The segment has not drained or the output has been reset.
 */
bool audio_finished(void);

/**
 * @brief Read the current audio master clock.
 *
 * @return Microseconds since the segment started, or zero before playback.
 */
int64_t audio_elapsed_us(void);

/**
 * @brief Estimate the audio clock at a recent system cycle count.
 *
 * The clock stops advancing during pause or underrun silence.
 *
 * @param cycle Timestamp in the same 32-bit cycle counter as k_cycle_get_32().
 *
 * @return Microseconds since the segment started, or zero if no interval matches.
 */
int64_t audio_at_cycle(uint32_t cycle);

/**
 * @brief Check DMA progress and read the first audio error.
 *
 * @retval 0 No error has been recorded.
 * @retval -ETIMEDOUT DMA completion notifications stopped.
 * @return Other negative errno values from decoding or playback.
 */
int audio_error(void);

/**
 * @brief Request a pause or resume at a DMA block boundary.
 *
 * Already queued blocks finish before the change takes effect.
 *
 * @param paused True to queue silence, false to resume PCM output.
 */
void audio_set_paused(bool paused);

/**
 * @brief Check whether playback has drained the queued media blocks.
 *
 * @retval true A pause is pending and no queued block contains media samples.
 * @retval false Playback is unpaused or media samples are still queued.
 */
bool audio_pause_settled(void);

/**
 * @brief Freeze the video tail clock after audio has drained.
 *
 * Call from the playback thread once the pause has settled.
 */
void audio_commit_pause(void);

/**
 * @brief Resume the video tail clock after a committed pause.
 *
 * Call from the playback thread after clearing the pause request.
 */
void audio_resume(void);

/**
 * @brief Read playback counters and output state.
 *
 * @param[out] stats Destination for the snapshot, or NULL to skip the read.
 */
void audio_get_stats(struct audio_stats *stats);

/**
 * @brief Stop DMA, join the audio worker and close the source.
 *
 * Read the final counters and error before stopping. This call clears both.
 */
void audio_stop(void);

#endif /* VIDEO_PLAYER_AUDIO_H_ */
