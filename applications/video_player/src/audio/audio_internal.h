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
#include <zephyr/media/aac.h>
#include <zephyr/sys/util.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(codec), okay) && IS_ENABLED(CONFIG_AUDIO) && \
	IS_ENABLED(CONFIG_AUDIO_CODEC)
#define VIDEO_AUDIO_DEVICE 1
#else
#define VIDEO_AUDIO_DEVICE 0
#endif

#define AUDIO_MAX_AAC_BYTES 8192U
#define AUDIO_MAX_BLOCK     (AAC_DECODER_FRAME_SAMPLES * AAC_DECODER_MAX_CHANNELS * 2U)
#define AUDIO_MAX_ASC       64U

/** True when playback stop was requested or the player cancel flag is set. */
bool audio_is_cancelled(void);

/** Latch the first error and wake any prefill waiter. */
void audio_note_error(int rc);

/** Return the latched audio error, or zero. */
int audio_shared_error(void);

/** Wake the audio stream prefill waiter. */
void audio_stream_wake(void);

#endif /* VIDEO_PLAYER_AUDIO_INTERNAL_H_ */
