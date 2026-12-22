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
 * @brief Validate MP4 timing and configure the shared AAC decoder.
 *
 * Call only while the producer is stopped.
 *
 * @param track MP4 audio track to validate.
 *
 * @retval 0 The decoder accepted the track.
 * @retval -EINVAL The timing metadata is invalid or the track is NULL.
 * @retval -EOVERFLOW The timeline exceeds the supported range.
 * @retval -ENOTSUP The codec, sample rate or channel count is unsupported.
 * @return Other negative errno values from the AAC decoder.
 */
int audio_stream_validate(const struct mp4_track *track);

/**
 * @brief Open the MP4 file and start the AAC producer.
 *
 * The worker owns its file handle until audio_stream_stop().
 *
 * @param path Absolute path to the MP4 file.
 * @param file_size Source length in bytes.
 * @param track_id Zero-based index of the AAC track.
 * @param start_media_us Movie time in microseconds, clamped to zero if negative.
 *
 * @retval 0 The producer has started.
 * @retval -EINVAL The source or track selection is invalid.
 * @return Other negative errno values from opening, seeking or decoder setup.
 */
int audio_stream_start(const char *path, uint64_t file_size, unsigned int track_id,
		       int64_t start_media_us);

/**
 * @brief Wait until the PCM ring is full or the audio track ends.
 *
 * @retval 0 Prefill is complete or the producer reached the end of the track.
 * @retval -ECANCELED Playback was cancelled.
 * @return Other negative errno values from the audio worker.
 */
int audio_stream_wait_prefill(void);

/**
 * @brief Consume one PCM block for the codec.
 *
 * Before EOF only complete blocks are returned. The last partial block is zero-padded.
 *
 * @param[out] dst Destination with room for one complete DMA block.
 * @param bytes Configured DMA block size in bytes.
 * @param[out] eof True when no more PCM follows this read.
 *
 * @return Valid PCM bytes excluding padding, or zero if no block is available.
 */
uint32_t audio_stream_take_block(uint8_t *dst, uint32_t bytes, bool *eof);

/**
 * @brief Check for unread PCM in the ring.
 *
 * @retval true The ring contains at least one byte.
 * @retval false The ring is empty.
 */
bool audio_stream_has_data(void);

/**
 * @brief Check whether the producer has finished writing PCM.
 *
 * @retval true The producer has finished, possibly with unread data in the ring.
 * @retval false The producer has not published the end of the stream.
 */
bool audio_stream_is_eof(void);

/**
 * @brief Read the decoded PCM format and track duration.
 *
 * @param[out] info Destination for the stream format and duration.
 */
void audio_stream_get_info(struct audio_stream_info *info);

/**
 * @brief Read the AAC producer counters and stream format.
 *
 * @param[out] stats Destination for the snapshot.
 */
void audio_stream_get_stats(struct audio_stream_stats *stats);

/**
 * @brief Wake the prefill waiter to recheck the stream state.
 */
void audio_stream_wake(void);

/**
 * @brief Join the producer, close the file and reset the PCM ring.
 *
 * Request cancellation before joining a producer that may be waiting for ring space.
 */
void audio_stream_stop(void);

#endif /* VIDEO_PLAYER_AUDIO_STREAM_H_ */
