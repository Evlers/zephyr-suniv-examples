/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AUDIO_PLAYER_H_
#define AUDIO_PLAYER_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/media/pcm.h>
#include "pcm_output.h"

#define AUDIO_PATH_MAX 96U

struct audio_status {
	char path[AUDIO_PATH_MAX];
	uint32_t sample_rate;
	uint32_t channels;
	uint32_t duration_ms;
	const char *format;
	bool direct;
	struct pcm_stream_format input;
	uint64_t bytes;
	uint32_t loops;
	uint32_t read_errors;
	struct pcm_output_stats output;
	int last_result;
	bool busy;
};

/**
 * @brief Queue one asynchronous audio playback request.
 *
 * @param path Absolute path on SD or USB storage. Copied before return.
 * @param loop True to restart at the beginning of the PCM payload.
 *
 * @retval 0 Request accepted. The worker publishes the result on completion.
 * @retval -EBUSY A playback request is already in progress.
 * @retval -EINVAL The path is missing or has an invalid prefix.
 * @retval -ENAMETOOLONG The path does not fit the request buffer.
 */
int audio_player_play(const char *path, bool loop);

/**
 * @brief Request cancellation and wait up to three seconds for cleanup.
 *
 * @retval 0 The worker closed the file and released its volume.
 * @retval -EALREADY Playback was already idle.
 * @retval -EAGAIN The stop request is pending.
 */
int audio_player_stop(void);

/**
 * @brief Snapshot the active or most recent playback request.
 *
 * @param[out] status Destination for playback metadata and counters.
 */
void audio_player_status(struct audio_status *status);

#endif /* AUDIO_PLAYER_H_ */
