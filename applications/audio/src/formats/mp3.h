/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Worker-owned MP3 input and PCM staging.
 */

#ifndef AUDIO_MP3_FILE_H_
#define AUDIO_MP3_FILE_H_

#include <zephyr/fs/fs.h>
#include <zephyr/media/mp3.h>

struct mp3_file {
	struct mp3_decoder decoder;
	uint8_t input[4096];
	size_t pos;
	size_t end;
	int16_t pcm[MP3_PCM_CAPACITY];
	size_t offset;
	size_t available;
	uint32_t rate;
	uint8_t channels;
};

/**
 * @brief Start decoding at the file's current position.
 *
 * @param[out] stream State and first PCM frame.
 * @param[in,out] file Open MP3 file.
 *
 * @retval 0 Ready for playback.
 * @retval -EBADMSG No playable audio.
 * @return Negative decoder or file error on failure.
 */
int mp3_file_start(struct mp3_file *stream, struct fs_file_t *file);

/**
 * @brief Copy PCM and retain any frame remainder for the next DMA block.
 *
 * @param[in,out] stream Active stream.
 * @param[in,out] file Compressed input.
 * @param[out] block Destination buffer.
 * @param size Capacity in bytes.
 * @param[out] written Valid PCM bytes in this block.
 *
 * @retval 0 Block filled or clean EOF reached.
 * @return Negative decoder or file error on failure.
 */
int mp3_file_read(struct mp3_file *stream, struct fs_file_t *file, uint8_t *block,
		  size_t size, size_t *written);

#endif /* AUDIO_MP3_FILE_H_ */
