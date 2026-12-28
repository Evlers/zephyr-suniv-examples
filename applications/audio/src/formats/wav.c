/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/sys/util.h>

#include "wav.h"

int wav_file_start(struct audio_input *in, struct wav_file *wav, uint32_t *duration_ms)
{
	int rc = wav_parse(&wav->info, audio_read_at, in, in->size);

	if (rc) {
		return rc;
	}
	wav->remaining = wav->info.data_size;
	uint64_t frames = wav->remaining / wav->info.block_align;
	uint32_t rate = wav->info.pcm.sample_rate;
	uint64_t seconds = frames / rate;

	if (seconds > UINT32_MAX / 1000U) {
		*duration_ms = UINT32_MAX;
	} else {
		uint64_t ms = seconds * 1000U + (frames % rate) * 1000U / rate;

		*duration_ms = MIN(ms, UINT32_MAX);
	}
	return 0;
}

int wav_file_read(struct audio_input *in, struct wav_file *wav, uint8_t *dst, size_t *bytes)
{
	uint64_t offset = wav->info.data_offset + (wav->info.data_size - wav->remaining);

	*bytes = MIN(*bytes, wav->remaining);
	int rc = audio_read_at(in, offset, dst, *bytes);

	if (!rc) {
		wav->remaining -= *bytes;
	}
	return rc;
}
