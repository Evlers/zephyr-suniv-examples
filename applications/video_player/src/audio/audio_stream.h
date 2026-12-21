/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * AAC stream producer and PCM ring buffer.
 */

#ifndef VIDEO_PLAYER_AUDIO_STREAM_H_
#define VIDEO_PLAYER_AUDIO_STREAM_H_

#include <stdbool.h>
#include <stdint.h>

struct mp4_track;

struct audio_stream_info {
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t block_samples;
	uint32_t block_bytes;
	uint32_t duration_ms;
};

struct audio_stream_stats {
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t aac_frames;
	uint64_t decode_us;
	uint32_t duration_ms;
};

/**
 * @brief Validate that a track can be decoded by the AAC-LC stream producer.
 *
 * @return 0, -ENOTSUP, or another negative configuration or parse error.
 */
int audio_stream_validate(const struct mp4_track *track);

/**
 * @brief Open the source, configure the AAC decoder and start the worker.
 *
 * The worker pre-decodes PCM into a fixed-size ring. Call
 * audio_stream_get_info() for the resulting stream format.
 *
 * @param path Absolute source path.
 * @param file_size Source file length in bytes.
 * @param track_id AAC track index in the MP4 file.
 * @param start_media_us Movie presentation time in microseconds to start at.
 *
 * @retval 0 Stream started.
 * @return Negative errno on source or decoder failure. The stream is stopped
 *         and any opened source is closed before returning an error.
 */
int audio_stream_start(const char *path, uint64_t file_size, unsigned int track_id,
		       int64_t start_media_us);

/** Wait until the PCM ring has prefilled or the producer stopped with an error. */
int audio_stream_wait_prefill(void);

/**
 * @brief Take one PCM block for the codec DMA.
 *
 * Before EOF only complete blocks are returned; after EOF the final partial
 * block is zero padded. Taking a block releases space in the ring.
 *
 * @return True when a block was filled, false when no complete data is ready.
 */
bool audio_stream_take_block(uint8_t *dst, uint32_t bytes);

/** True when the ring currently holds unread bytes. */
bool audio_stream_has_data(void);

/** True once the producer has published end of stream or stopped. */
bool audio_stream_is_eof(void);

void audio_stream_get_info(struct audio_stream_info *info);
void audio_stream_get_stats(struct audio_stream_stats *stats);

/** Wake a blocked prefill waiter after an error is latched. */
void audio_stream_wake(void);

/** Stop the worker, close the source and reset the PCM ring and statistics. */
void audio_stream_stop(void);

#endif /* VIDEO_PLAYER_AUDIO_STREAM_H_ */
