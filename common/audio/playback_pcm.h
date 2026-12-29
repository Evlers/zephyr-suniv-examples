/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PLAYBACK_PCM_H_
#define PLAYBACK_PCM_H_

#include <zephyr/media/audio/pcm.h>

#if defined(CONFIG_PLAYER_PCM_S24)
#define PLAYBACK_BITS 24U
#elif defined(CONFIG_PLAYER_PCM_S32)
#define PLAYBACK_BITS 32U
#else
#define PLAYBACK_BITS 16U
#endif

/* Bytes per sample in the interleaved codec buffer; S24/S32 use 32-bit words. */
#define PLAYBACK_BYTES (PLAYBACK_BITS == 16U ? 2U : 4U)

/**
 * @brief Describe the application's interleaved codec buffer.
 *
 * @param rate Sample rate in Hz.
 * @param channels Mono or stereo channels.
 *
 * @return Signed little-endian format with PLAYBACK_BITS MSB-aligned valid bits.
 */
static inline struct pcm_stream_format playback_format(uint32_t rate, uint16_t channels)
{
	return (struct pcm_stream_format){
		.sample_rate = rate,
		.channels = channels,
		.format = PLAYBACK_BITS == 16U ? PCM_S16_LE : PCM_S32_LE,
		.valid_bits = PLAYBACK_BITS,
	};
}

#endif /* PLAYBACK_PCM_H_ */
