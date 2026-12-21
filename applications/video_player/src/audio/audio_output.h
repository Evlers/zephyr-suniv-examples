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

/** True when the board has a usable internal audio codec device. */
bool audio_output_device_ready(void);

/**
 * @brief Configure the codec DAC from the stream format.
 *
 * @retval 0 Codec configured and output state reset.
 * @return Negative errno on codec configuration failure.
 */
int audio_output_configure(const struct audio_stream_info *info);

/**
 * @brief Start codec DMA after the first video frame has been latched.
 *
 * @retval 0 Success. Check audio_output_active() to see whether PCM blocks
 *           were available to start the hardware clock.
 * @return Negative errno on codec failure.
 */
int audio_output_begin(void);

/** True once audio DMA has started and not been stopped. */
bool audio_output_active(void);

/** True once all decoded PCM has been submitted and played out. */
bool audio_output_finished(void);

/** Current continuous playback media time in microseconds since segment start. */
int64_t audio_output_elapsed_us(void);

/** Notify the output module that pause or resume was requested. */
void audio_output_set_paused(bool paused);

/** True when pause was requested and queued media blocks have drained. */
bool audio_output_pause_settled(void);

/**
 * @brief Commit a paused output state after media blocks have drained.
 *
 * The codec DMA keeps running with silence so resume does not reinitialize
 * the DAC. Call from the playback thread.
 */
void audio_output_commit_pause(void);

/** Resume PCM output at the next block boundary after a committed pause. */
void audio_output_resume(void);

void audio_output_get_stats(struct audio_output_stats *stats);

/** Stop codec DMA, release the output state and power down the codec output. */
void audio_output_stop(void);

#endif /* VIDEO_PLAYER_AUDIO_OUTPUT_H_ */
