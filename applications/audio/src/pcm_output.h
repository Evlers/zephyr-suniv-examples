/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_PCM_OUTPUT_H_
#define AUDIO_PCM_OUTPUT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct suniv_codec_stats;

struct pcm_output_stats {
	int64_t elapsed_ms;
	uint32_t blocks;
	uint32_t underruns;
	uint32_t drops;
	bool finished;
};

/**
 * @brief Produce one complete PCM block from the playback worker.
 *
 * @param[in,out] context Reader state.
 * @param[out] block Writable storage valid only during the call.
 * @param size Block size in bytes.
 * @param[out] last True to drain after this block.
 *
 * @retval 0 Block filled.
 * @return Negative read error.
 */
typedef int (*pcm_fill_fn)(void *context, uint8_t *block, size_t size, bool *last);

/**
 * @brief Check whether the playback codec initialized successfully.
 *
 * @retval true The codec is available.
 * @retval false The codec is unavailable.
 */
bool pcm_output_ready(void);

/**
 * @brief Reset the idle output before publishing a new playback request.
 */
void pcm_output_reset(void);

/**
 * @brief Play the configured PCM stream synchronously from one worker thread.
 *
 * @param rate Sample rate in Hz.
 * @param channels Mono or stereo channel count.
 * @param fill Producer called outside the codec lock.
 * @param[in,out] context Producer state valid until this function returns.
 *
 * @retval 0 Playback finished or was stopped.
 * @retval -EINVAL A producer was not supplied.
 * @retval -ENODEV Codec unavailable.
 * @retval -ENOTSUP Unsupported PCM format.
 * @retval -ETIMEDOUT No DMA progress within the allowed time.
 * @return Other negative producer or codec error.
 */
int pcm_output_play(uint32_t rate, uint8_t channels, pcm_fill_fn fill, void *context);

/**
 * @brief Check whether the playback worker should abandon input.
 *
 * @retval true A stop request is pending.
 * @retval false Input processing may continue.
 */
bool pcm_output_cancelled(void);

/**
 * @brief Wake the worker and request cancellation of the current stream.
 */
void pcm_output_cancel(void);

/**
 * @brief Snapshot the current or most recent stream counters.
 *
 * @param[out] stats Destination for stream statistics.
 */
void pcm_output_get_stats(struct pcm_output_stats *stats);

/**
 * @brief Read cumulative hardware diagnostics.
 *
 * @param[out] stats Destination for codec counters.
 *
 * @retval 0 Counters available.
 * @return Negative device error.
 */
int pcm_output_get_codec_stats(struct suniv_codec_stats *stats);

#endif /* AUDIO_PCM_OUTPUT_H_ */
