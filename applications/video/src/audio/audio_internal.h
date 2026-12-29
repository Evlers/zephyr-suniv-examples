/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal interfaces shared by the video player audio modules.
 */

#ifndef VIDEO_PLAYER_AUDIO_INTERNAL_H_
#define VIDEO_PLAYER_AUDIO_INTERNAL_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/devicetree.h>
#include <zephyr/media/audio/codecs/aac.h>
#include "playback_pcm.h"
#include <zephyr/sys/util.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(codec), okay) && IS_ENABLED(CONFIG_AUDIO) && \
	IS_ENABLED(CONFIG_AUDIO_CODEC)
#define VIDEO_AUDIO_DEVICE 1
#else
#define VIDEO_AUDIO_DEVICE 0
#endif

#define AUDIO_MAX_AAC_BYTES 8192U
#define AUDIO_MAX_BLOCK     (AAC_DECODER_FRAME_SAMPLES * AAC_DECODER_MAX_CHANNELS * PLAYBACK_BYTES)
#define AUDIO_MAX_ASC       64U

/**
 * @brief Check for an audio or player stop request.
 *
 * @retval true A stop request is pending.
 * @retval false The worker may continue.
 */
bool audio_is_cancelled(void);

/**
 * @brief Record the first audio error and wake the prefill waiter.
 *
 * @param rc Negative errno to record, or zero to wake the waiter without an error.
 */
void audio_note_error(int rc);

/**
 * @brief Read the first audio error without checking DMA progress.
 *
 * @retval 0 No error has been recorded.
 * @return The first negative errno recorded for this segment.
 */
int audio_shared_error(void);

/**
 * @brief Wake the prefill waiter to recheck the stream state.
 */
void audio_stream_wake(void);

#endif /* VIDEO_PLAYER_AUDIO_INTERNAL_H_ */
