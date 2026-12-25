/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Codec DMA output, pause handling and the audio master clock.
 */

#ifndef VIDEO_PLAYER_AUDIO_OUTPUT_H_
#define VIDEO_PLAYER_AUDIO_OUTPUT_H_

#include <stdbool.h>
#include <stdint.h>

struct audio_stream_info;

struct audio_output_stats {
	uint32_t dma_blocks;
	uint32_t underruns;
	bool active;
	bool finished;
};

/**
 * @brief Check whether the playback codec is ready.
 *
 * @retval true The codec is available for playback.
 * @retval false The codec is unavailable.
 */
bool audio_output_device_ready(void);

/**
 * @brief Configure the codec for the selected PCM output width.
 *
 * @param info Stream format and DMA block size in bytes.
 *
 * @retval 0 The codec accepted the format.
 * @retval -EINVAL The format is missing or the block size is invalid.
 * @return Other negative errno values from the codec.
 */
int audio_output_configure(const struct audio_stream_info *info);

/**
 * @brief Start the audio clock for the selected segment.
 *
 * Wait for prefill before calling this function.
 *
 * @retval 0 Output started or the segment contains no remaining PCM.
 * @retval -ECANCELED Playback was cancelled.
 * @retval -EINVAL Output is unconfigured or already active.
 * @return Other negative errno values from the decoder or codec.
 */
int audio_output_begin(void);

/**
 * @brief Check whether the current segment started audio DMA.
 *
 * @retval true DMA started and the output has not been stopped.
 * @retval false No audio clock is active.
 */
bool audio_output_active(void);

/**
 * @brief Check whether the audio segment has drained.
 *
 * @retval true The segment had no PCM or its final DMA block completed.
 * @retval false The segment has not drained or the output has been reset.
 */
bool audio_output_finished(void);

/**
 * @brief Estimate the audio clock at a recent system cycle count.
 *
 * The clock stops advancing during pause or underrun silence.
 *
 * @param cycle Timestamp in the same 32-bit cycle counter as k_cycle_get_32().
 *
 * @return Microseconds since the segment started, or zero if no interval matches.
 */
int64_t audio_output_at(uint32_t cycle);

/**
 * @brief Detect stalled DMA transfers.
 *
 * Latch -ETIMEDOUT after four block periods plus 100 ms without a completion.
 */
void audio_output_check_progress(void);

/**
 * @brief Request a pause or resume at a DMA block boundary.
 *
 * Already queued blocks finish before the change takes effect.
 *
 * @param paused True to queue silence, false to resume PCM output.
 */
void audio_output_set_paused(bool paused);

/**
 * @brief Check whether playback has drained the queued media blocks.
 *
 * @retval true A pause is pending and no queued block contains media samples.
 * @retval false Playback is unpaused or media samples are still queued.
 */
bool audio_output_pause_settled(void);

/**
 * @brief Freeze the video tail clock after audio has drained.
 *
 * Call from the playback thread once the pause has settled.
 */
void audio_output_commit_pause(void);

/**
 * @brief Resume the video tail clock after a committed pause.
 *
 * Call from the playback thread after clearing the pause request.
 */
void audio_output_resume(void);

/**
 * @brief Read playback counters and output state.
 *
 * @param[out] stats Destination for the snapshot.
 */
void audio_output_get_stats(struct audio_output_stats *stats);

/**
 * @brief Stop the codec and clear the playback clock and counters.
 *
 * Invalidate pending callbacks before releasing the DMA slots.
 */
void audio_output_stop(void);

#endif /* VIDEO_PLAYER_AUDIO_OUTPUT_H_ */
