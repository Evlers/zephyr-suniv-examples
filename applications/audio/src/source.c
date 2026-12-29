/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "pcm_output.h"
#include "source.h"
#include "playback_pcm.h"

int audio_source_close(struct audio_source *source)
{
#if defined(CONFIG_FLAC_DECODER)
	if (source->format == AUDIO_FLAC) {
		flac_file_close(&source->flac);
	}
#endif
#if defined(CONFIG_AUDIO_PLAYER_OGG)
	if (source->format == AUDIO_VORBIS || source->format == AUDIO_OPUS) {
		ogg_file_close(&source->ogg);
	}
#endif
	int ret = fs_close(&source->input.file);

	media_volume_release(source->volume);
	source->volume = MEDIA_VOLUME_NONE;
	return ret;
}

const char *audio_format_name(enum audio_format format)
{
	switch (format) {
	case AUDIO_WAV:
		return "WAV";
	case AUDIO_FLAC:
		return "FLAC";
	case AUDIO_VORBIS:
		return "Ogg Vorbis";
	case AUDIO_OPUS:
		return "Ogg Opus";
	case AUDIO_MP3:
		return "MP3";
	case AUDIO_ADTS:
		return "AAC (ADTS)";
	case AUDIO_M4A:
		return "M4A (AAC-LC)";
	default:
		return "unknown";
	}
}

#if defined(CONFIG_MP3_DECODER)
static int start_mp3(struct audio_source *source)
{
	struct fs_file_t *file = &source->input.file;
	int rc = fs_seek(file, 0, FS_SEEK_SET);

	return rc ? rc : mp3_file_start(&source->mp3, file);
}
#endif

static int prepare(struct audio_source *source)
{
	struct pcm_stream_format in;
	int ret = audio_probe(&source->input, &source->format);

	if (ret) {
		return ret;
	}
	switch (source->format) {
	case AUDIO_WAV:
		ret = wav_file_start(&source->input, &source->wav, &source->duration_ms);
		if (ret) {
			return ret;
		}
		in = source->wav.info.pcm;
		break;
#if defined(CONFIG_AUDIO_PLAYER_OGG)
	case AUDIO_VORBIS:
	case AUDIO_OPUS:
		ret = ogg_file_start(&source->ogg, &source->input, source->format,
				     &in, &source->duration_ms);
		if (ret) {
			return ret;
		}
		break;
#endif
#if defined(CONFIG_FLAC_DECODER)
	case AUDIO_FLAC:
		ret = flac_file_start(&source->flac, &source->input, &in, &source->duration_ms);
		if (ret) {
			return ret;
		}
		break;
#endif
#if defined(CONFIG_MP3_DECODER)
	case AUDIO_MP3:
		ret = start_mp3(source);
		if (ret) {
			return ret;
		}
		in = (struct pcm_stream_format){
			.sample_rate = source->mp3.rate,
			.channels = source->mp3.channels,
			.format = PCM_S16_LE,
			.valid_bits = 16,
		};
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_AAC)
	case AUDIO_ADTS:
	case AUDIO_M4A:
		ret = aac_file_start(&source->aac, &source->input, source->format,
				     &in, &source->duration_ms);
		if (ret) {
			return ret;
		}
		break;
#endif
	default:
		return -ENOTSUP;
	}
	if (in.channels > 2 || (in.channel_mask &&
	    in.channel_mask != (in.channels == 2 ? 3U : 4U))) {
		return -ENOTSUP;
	}
	struct pcm_stream_format out = playback_format(in.sample_rate, in.channels);

	source->sample_rate = in.sample_rate;
	source->channels = in.channels;
	source->input_frame = pcm_frame_bytes(&in);
	source->output_frame = pcm_frame_bytes(&out);
	source->direct = in.format == out.format && in.valid_bits == out.valid_bits &&
			 in.valid_bits == 8U * pcm_sample_bytes(in.format);
	return pcm_converter_init(&source->converter, &in, &out, PCM_MAP_AUTO);
}

int audio_source_open(struct audio_source *source, const char *path, bool loop)
{
	int ret;

	memset(source, 0, sizeof(*source));
	ret = media_volume_acquire(path, &source->volume);
	if (ret != 0) {
		printk("audio: cannot mount volume for %s: %d\n", path, ret);
		return ret;
	}
	fs_file_t_init(&source->input.file);
	ret = fs_open(&source->input.file, path, FS_O_READ);
	if (ret != 0) {
		media_volume_release(source->volume);
		printk("audio: open %s failed: %d\n", path, ret);
		return ret;
	}

	source->loop = loop;
	ret = prepare(source);
	if (ret != 0) {
		if (ret != -ECANCELED) {
			printk("audio: %s: %s stream open failed: %d\n", path,
			       audio_format_name(source->format), ret);
		}
		(void)audio_source_close(source);
	}
	return ret;
}

static int rewind_source(struct audio_source *source)
{
	int ret = 0;

	switch (source->format) {
	case AUDIO_WAV:
		source->wav.remaining = source->wav.info.data_size;
		break;
#if defined(CONFIG_AUDIO_PLAYER_OGG)
	case AUDIO_VORBIS:
	case AUDIO_OPUS:
		ret = ogg_file_rewind(&source->ogg);
		break;
#endif
#if defined(CONFIG_FLAC_DECODER)
	case AUDIO_FLAC:
		ret = flac_file_rewind(&source->flac, &source->input);
		break;
#endif
#if defined(CONFIG_MP3_DECODER)
	case AUDIO_MP3:
		ret = start_mp3(source);
		if (!ret && (source->mp3.rate != source->sample_rate ||
			     source->mp3.channels != source->channels)) {
			return -ENOTSUP;
		}
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_AAC)
	case AUDIO_M4A:
	case AUDIO_ADTS:
		ret = aac_file_rewind(&source->aac, &source->input);
		if (!ret && (aac_decoder_sample_rate(&source->aac.decoder) != source->sample_rate ||
			     aac_decoder_channels(&source->aac.decoder) != source->channels)) {
			return -ENOTSUP;
		}
		break;
#endif
	default:
		return -ENOTSUP;
	}
	if (!ret) {
		source->loops++;
	}
	return ret;
}

static bool at_end(const struct audio_source *source)
{
	switch (source->format) {
	case AUDIO_WAV:
		return !source->wav.remaining;
#if defined(CONFIG_AUDIO_PLAYER_OGG)
	case AUDIO_VORBIS:
	case AUDIO_OPUS:
		return !source->ogg.remaining;
#endif
#if defined(CONFIG_FLAC_DECODER)
	case AUDIO_FLAC:
		return !source->flac.available;
#endif
#if defined(CONFIG_MP3_DECODER)
	case AUDIO_MP3:
		return !source->mp3.available;
#endif
#if defined(CONFIG_AUDIO_PLAYER_AAC)
	case AUDIO_ADTS:
	case AUDIO_M4A:
		return !source->aac.available;
#endif
	default:
		return true;
	}
}

/* Read whole source frames and report only valid output bytes. */
static int read_frames(struct audio_source *source, uint8_t *dst, size_t capacity, size_t *written)
{
	size_t frames = capacity / source->output_frame;
	uint8_t *input = source->direct ? dst : source->staging;
	int ret;

	if (!source->direct) {
		frames = MIN(frames, sizeof(source->staging) / source->input_frame);
	}
	size_t bytes = frames * source->input_frame;

	switch (source->format) {
	case AUDIO_WAV:
		ret = wav_file_read(&source->input, &source->wav, input, &bytes);
		break;
#if defined(CONFIG_AUDIO_PLAYER_OGG)
	case AUDIO_VORBIS:
	case AUDIO_OPUS:
		ret = ogg_file_read(&source->ogg, input, &bytes);
		break;
#endif
#if defined(CONFIG_FLAC_DECODER)
	case AUDIO_FLAC:
		ret = flac_file_read(&source->flac, input, &bytes);
		break;
#endif
#if defined(CONFIG_MP3_DECODER)
	case AUDIO_MP3:
		ret = mp3_file_read(&source->mp3, &source->input.file, input, bytes, &bytes);
		break;
#endif
#if defined(CONFIG_AUDIO_PLAYER_AAC)
	case AUDIO_ADTS:
	case AUDIO_M4A:
		ret = aac_file_read(&source->aac, &source->input, input, bytes, &bytes);
		break;
#endif
	default:
		return -ENOTSUP;
	}
	if (ret || !bytes || bytes % source->input_frame) {
		return ret ? ret : -EIO;
	}
	frames = bytes / source->input_frame;
	*written = frames * source->output_frame;
	if (source->direct) {
		return 0;
	}
	const void *src[] = {input};
	void *out[] = {dst};

	return pcm_convert_frames(&source->converter, src, frames, out, capacity / source->output_frame);
}

int audio_source_read(struct audio_source *source, uint8_t *block, size_t size, bool *last)
{
	size_t done = 0;

	if (!size || !source->output_frame || size % source->output_frame) {
		return -EINVAL;
	}
	while (done < size) {
		size_t bytes;
		int ret;

		if (pcm_output_cancelled()) {
			return -ECANCELED;
		}
		if (at_end(source)) {
			if (!source->loop) {
				break;
			}
			ret = rewind_source(source);
			if (ret != 0) {
				return ret;
			}
		}
		ret = read_frames(source, block + done, size - done, &bytes);
		if (ret) {
			return ret;
		}
		done += bytes;
		/* Reuse a complete short WAV already in this block. Leave any
		 * partial repeat to the file reader so its position stays exact.
		 */
		if (source->loop && source->format == AUDIO_WAV && !source->wav.remaining) {
			uint64_t frames = source->wav.info.data_size / source->input_frame;

			if (frames > done / source->output_frame) {
				continue;
			}
			size_t period = (size_t)frames * source->output_frame;

			while (done >= period && size - done >= period) {
				memcpy(block + done, block + done - period, period);
				done += period;
				source->loops++;
			}
		}
	}
	if (!done) {
		return -ENODATA;
	}
	if (done < size) {
		memset(block + done, 0, size - done);
	}
	source->bytes += done;
	*last = !source->loop && at_end(source);
	return 0;
}
