/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single-owner MP4 playback worker and presentation clock.
 */

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/media/container/mp4.h>
#include <zephyr/media/container/mp4_timeline.h>
#include "audio.h"
#include "decoder.h"
#include "display.h"
#include "mp4_reader.h"
#include "picture.h"
#include "player.h"
#include "presenter.h"
#include "video_file.h"

LOG_MODULE_REGISTER(video_app);

static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(job, 0, 1);
static K_SEM_DEFINE(wake, 0, 1);
static atomic_t stopping;
static char path[160];
static int32_t seek_ms;
static bool paused, running;
static struct progress status;
static union mp4_workspace demux;
static struct video_file file;

struct timeline {
	bool started, resumed;
	uint32_t edge;
	uint64_t cycles;
	int64_t last_pts;
};

static void publish(struct progress *stats, int64_t start)
{
	struct audio_stats audio;

	audio_get_stats(&audio);
	stats->audio_rate = audio.sample_rate;
	stats->audio_channels = audio.channels;
	stats->audio_frames = audio.aac_frames;
	stats->audio_blocks = audio.dma_blocks;
	stats->audio_underruns = audio.underruns;
	stats->audio_decode_us = audio.decode_us;
	if (audio.error) {
		stats->audio_error = audio.error;
	}
	stats->elapsed_ms = k_uptime_get() - start;
	k_mutex_lock(&lock, K_FOREVER);
	status = *stats;
	k_mutex_unlock(&lock);
}

/* Return one to restart at a sync sample. The pause interval never
 * advances the media clock. A seek while paused is applied on resume.
 *
 * With audio as the master clock, delay_us is relative to the first video
 * frame and the call time is aligned to a predicted VSYNC edge so the latch
 * lands near the audio timestamp.
 */
static int wait_control(struct timeline *clock, int64_t delay_us, int32_t *target,
			bool audio_master, bool wait_time)
{
	for (;;) {
		k_mutex_lock(&lock, K_FOREVER);
		bool hold = paused;
		if (atomic_get(&stopping)) {
			k_mutex_unlock(&lock);
			return -ECANCELED;
		}
		if (!hold && seek_ms >= 0) {
			*target = seek_ms;
			seek_ms = -1;
			k_mutex_unlock(&lock);
			return 1;
		}
		k_mutex_unlock(&lock);

		if (audio_master) {
			int err = audio_error();

			if (err) {
				return err;
			}
		}
		bool draining = false;

		if (hold) {
			if (audio_master) {
				if (!audio_pause_settled() && !audio_finished()) {
					if (!wait_time) {
						return 0;
					}
					/* Let in-flight DMA blocks finish while the
					 * pause request drains. */
					draining = true;
				} else {
					audio_commit_pause();
				}
			}
			if (!draining) {
				k_sem_take(&wake, audio_master ? K_MSEC(20) : K_FOREVER);
				if (clock->started || delay_us) {
					uint32_t period = 0;

					clock->edge = screen_edge(&period);
					clock->resumed = true;
				}
				continue;
			}
		} else if (audio_master) {
			audio_resume();
		}
		if (!wait_time || (!clock->started && !audio_master && !delay_us)) {
			return 0;
		}
		if (audio_master) {
			int64_t elapsed = audio_elapsed_us();

			if (elapsed >= delay_us) {
				return 0;
			}
			uint32_t period = 0;
			uint32_t edge = screen_edge(&period);

			if (!period || period > k_ms_to_cyc_ceil32(100)) {
				if (elapsed + 5000 >= delay_us) {
					return 0;
				}
			} else {
				uint32_t now = k_cycle_get_32();
				int32_t to_next = (int32_t)(edge + period - now);

				if (to_next <= 0) {
					uint32_t steps =
						(uint32_t)((-(int64_t)to_next) / period) + 1U;

					to_next += (int32_t)(steps * period);
				}
				int64_t period_us = k_cyc_to_us_floor32(period);
				int64_t to_next_us = k_cyc_to_us_floor32((uint32_t)to_next);

				if (period_us <= 0 || period_us > 100000 ||
				    to_next_us > period_us * 2) {
					if (elapsed + 5000 >= delay_us) {
						return 0;
					}
				} else {
					int64_t next_audio = elapsed + to_next_us;
					int64_t half = period_us / 2;
					int64_t k = 0;

					if (next_audio < delay_us - half) {
						int64_t diff = (delay_us - half) - next_audio;

						k = (diff + period_us - 1) / period_us;
					}
					int64_t latch_audio = next_audio + k * period_us;
					int64_t lead = half;

					if (lead > 8000) {
						lead = 8000;
					}
					if (elapsed >= latch_audio - lead) {
						return 0;
					}
				}
			}
		} else {
			if (!delay_us) {
				return 0;
			}
			uint32_t period;
			uint32_t edge = screen_edge(&period);

			clock->cycles += (uint32_t)(edge - clock->edge);
			clock->edge = edge;
			uint32_t age = k_cycle_get_32() - edge;

			if (age > k_ms_to_cyc_ceil32(CONFIG_DISPLAY_SUNIV_VSYNC_TIMEOUT_MS)) {
				return -ETIMEDOUT;
			}
			if (!period || period > k_ms_to_cyc_ceil32(100)) {
				return 0;
			}
			if (k_us_to_cyc_floor64(delay_us) <=
				    clock->cycles + period + period / 2U &&
			    age >= k_us_to_cyc_ceil32(1000)) {
				return 0;
			}
		}
#ifdef CONFIG_TIMEOUT_64BIT
		k_sem_take(&wake, K_TIMEOUT_ABS_TICKS(k_uptime_ticks() + 1));
#else
		k_sem_take(&wake, K_TICKS(1));
#endif
	}
}

static int close_stream(void)
{
	audio_stop();
	mp4_reader_stop();
	int fence = present_collect(NULL);

	if (fence && fence != -ENODATA) {
		return fence;
	}
	/* A failed fence must leave decoder memory intact. Retry on next play. */
	int rc = screen_close();

	return rc ? rc : decoder_close();
}

static int read_and_submit(struct progress *stats, bool drain)
{
	const struct mp4_packet *packet = NULL;
	uint8_t discarded;
	uint32_t before;
	int rc;

	if (!drain) {
		before = k_cycle_get_32();
		rc = mp4_reader_next(&packet);
		stats->stall_us += k_cyc_to_us_floor32(k_cycle_get_32() - before);
		if (rc) {
			return rc;
		}
		stats->pages = packet->pages;
		if (atomic_get(&stopping)) {
			return -ECANCELED;
		}
	}
	before = k_cycle_get_32();
	rc = decoder_submit(packet, &discarded);
	if (!rc) {
		stats->discarded += discarded;
	}
	stats->decode_us += k_cyc_to_us_floor32(k_cycle_get_32() - before);
	if (packet && !rc) {
		mp4_reader_release();
	}
	return rc;
}

struct output_state {
	struct timeline clock;
	struct picture front;
	struct picture pending;
	uint32_t previous;
	bool has_previous;
	int64_t segment_start_us;
	bool audio_master;
};

/* A DEFE write-back owns its source only until completion. Direct scanout
 * keeps it for another frame. In either case the decode worker alone returns
 * the lease, after the corresponding display commit has been acknowledged.
 */
static int complete_frame(struct output_state *out, struct progress *stats,
			  int64_t start)
{
	struct display_result r;
	uint32_t before = k_cycle_get_32();
	int rc = present_collect(&r);

	stats->display_wait_us += k_cyc_to_us_floor32(k_cycle_get_32() - before);
	if (rc) {
		return rc;
	}
	if (r.error) {
		return r.error;
	}
	stats->display_us += r.elapsed_us;
	if (!out->clock.started) {
		out->clock.edge = r.edge;
		out->clock.started = true;
	}
	if (out->has_previous) {
		uint32_t interval = k_cyc_to_us_floor32(r.edge - out->previous);

		stats->interval_us += interval;
		stats->intervals++;
		stats->max_interval_us = MAX(stats->max_interval_us, interval);
	}
	out->has_previous = true;
	out->previous = r.edge;
	out->clock.last_pts = out->pending.pts;
	stats->position_ms =
		out->pending.media_us > 0 ? (uint64_t)out->pending.media_us / 1000U : 0U;
	if (out->audio_master && r.audio_us >= 0) {
		int64_t target_us = out->pending.media_us - out->segment_start_us;

		if (target_us >= 0) {
			int64_t err_us = r.audio_us - target_us;
			uint32_t abs_us = (uint32_t)(err_us >= 0 ? err_us : -err_us);

			stats->av_sync_abs_us += abs_us;
			stats->av_sync_signed_us += err_us;
			if (err_us < 0) {
				stats->video_ahead_us = MAX(stats->video_ahead_us, abs_us);
			} else {
				stats->video_behind_us = MAX(stats->video_behind_us, abs_us);
			}
			stats->av_sync_frames++;
			stats->av_sync_max_us = MAX(stats->av_sync_max_us, abs_us);
		}
	}
	before = k_cycle_get_32();
	rc = decoder_recycle(stats->writeback ? &out->pending : &out->front);
	stats->decode_us += k_cyc_to_us_floor32(k_cycle_get_32() - before);
	if (rc) {
		return rc;
	}
	if (!stats->writeback) {
		out->front = out->pending;
	}
	out->pending.lease = NULL;
	stats->frames++;
	publish(stats, start);
	return 0;
}

static int wait_audio_tail(struct timeline *clock, int32_t *target, bool audio_master)
{
	if (!audio_master) {
		return 0;
	}
	for (;;) {
		int rc = wait_control(clock, 0, target, true, false);

		if (rc) {
			return rc;
		}
		int err = audio_error();

		if (err) {
			return err;
		}
		if (!audio_active() || audio_finished()) {
			return 0;
		}
		k_sem_take(&wake, K_MSEC(5));
	}
}

static int track_seek_target(const struct mp4_track *track, int32_t target_ms, uint64_t *dts)
{
	if (track == NULL || dts == NULL || target_ms < 0 || track->timescale == 0U) {
		return -EINVAL;
	}
	int64_t edit_start_us = track_edit_start_us(track);
	int64_t target_us = (int64_t)target_ms * 1000LL;
	int64_t offset_us = target_us - edit_start_us;

	if (offset_us < 0) {
		offset_us = 0;
	}
	int64_t delta = media_signed_us_to_ticks(offset_us, track->timescale);

	if (delta > INT64_MAX - track->edit_media_time) {
		return -EOVERFLOW;
	}
	int64_t raw = track->edit_media_time + delta;

	if (raw < 0) {
		raw = 0;
	}
	*dts = (uint64_t)raw;
	return 0;
}

static int play_segment(unsigned int id, int audio_id, uint64_t file_size,
			struct progress *stats, int64_t start, int32_t *target)
{
	const struct mp4_track *track = mp4_track_get(&demux, id);
	struct output_state out = {0};
	struct timeline *clock = &out.clock;
	uint32_t index;
	uint64_t seek_dts;
	int rc = track_seek_target(track, *target, &seek_dts);

	if (rc) {
		return rc;
	}
	rc = mp4_seek_sync(&demux, id, seek_dts, &index);
	if (rc) {
		return rc;
	}
	int64_t edit_start = track_edit_start_us(track);
	int64_t edit_end = track_edit_end_us(track);
	int64_t requested = (int64_t)*target * 1000LL;

	rc = decoder_open(track);
	if (rc) {
		return rc;
	}
	rc = screen_open(track->width, track->height, &stats->writeback);
	if (rc) {
		return rc;
	}
	uint32_t expected = track->samples - index;
	uint32_t counted = stats->frames + stats->discarded + stats->late_dropped + stats->clipped;

	stats->first = index;
	stats->parallel = IS_ENABLED(CONFIG_VIDEO_PLAYER_PIPELINE) && stats->writeback;
	publish(stats, start);
	mp4_reader_start(id, index, track->samples);
	bool draining = false;
	bool audio_master = false;

	for (;;) {
		/* The next access unit can use the spare lease while DEFE consumes
		 * the previous one. Never submit twice without collecting the fence.
		 */
		if (!draining && !atomic_get(&stopping)) {
			draining = index == track->samples;
			rc = read_and_submit(stats, draining);
			if (rc) {
				return rc;
			}
			if (!draining) {
				index++;
			}
		}
		if (out.pending.lease) {
			rc = complete_frame(&out, stats, start);
			if (rc) {
				return rc;
			}
		}
		rc = wait_control(clock, 0, target, audio_master, false);
		if (rc) {
			return rc;
		}

		struct picture pic;

		rc = decoder_next(&pic);
		if (rc == -EAGAIN && !draining) {
			continue;
		}
		if (rc == -ENODATA && draining) {
			break;
		}
		if (rc) {
			return rc;
		}
		if (pic.pts < -((int64_t)UINT32_MAX) ||
		    pic.pts > (int64_t)track->duration + UINT32_MAX) {
			return -EOVERFLOW;
		}
		int64_t media_us = track_pts_us(track, pic.pts);

		/* Pre-roll pictures may be required as references, but must never
		 * reach scanout outside the selected edit.
		 */
		if (media_us < edit_start || media_us >= edit_end) {
			if (media_us >= edit_end) {
				/* Output is in presentation order. The rest is outside the edit. */
				stats->clipped = counted + expected - stats->frames -
						 stats->discarded - stats->late_dropped;
				rc = decoder_recycle(&pic);
				if (rc) {
					return rc;
				}
				break;
			}
			stats->clipped++;
			rc = decoder_recycle(&pic);
			if (rc) {
				return rc;
			}
			continue;
		}
		pic.media_us = media_us;
		bool first = !clock->started;

		if (!first && pic.pts < clock->last_pts) {
			return -EBADMSG;
		}
		if (first) {
			/* Include the leading empty edit on play or a seek into the gap.
			 * Otherwise start at the actual first reordered picture.
			 */
			out.segment_start_us = requested <= edit_start ? requested : media_us;
			if (audio_id >= 0) {
				rc = audio_start(path, file_size, (unsigned int)audio_id,
						 out.segment_start_us, &stopping);
				if (!rc) {
					rc = audio_wait_prefill();
				}
				if (rc) {
					stats->audio_error = rc;
					return rc;
				}
				rc = wait_control(clock, 0, target, false, false);
				if (rc) {
					return rc;
				}
				if (media_us == out.segment_start_us) {
					out.pending = pic;
					rc = present_submit(&pic, false);
					if (!rc) {
						rc = complete_frame(&out, stats, start);
					}
					if (rc) {
						return rc;
					}
				}
				rc = audio_begin();
				if (rc) {
					return rc;
				}
				audio_master = audio_active();
				out.audio_master = audio_master;
				publish(stats, start);
				if (clock->started) {
					continue;
				}
			}
			uint32_t period;

			clock->edge = screen_edge(&period);
		}
		int64_t delay_us = media_us - out.segment_start_us;

		/* Spend available pacing time on conversion, leaving only the plane
		 * update for the target VSYNC. With no slack the presenter still
		 * overlaps conversion with decoding the next picture.
		 */
		if (audio_master && stats->writeback && audio_elapsed_us() < delay_us) {
			uint32_t before = k_cycle_get_32();

			rc = screen_prepare(&pic);
			stats->display_us += k_cyc_to_us_floor32(k_cycle_get_32() - before);
			if (rc) {
				return rc;
			}
		}
		rc = wait_control(clock, delay_us, target, audio_master, true);
		if (rc) {
			return rc;
		}
		/* Return the output lease, never drop compressed reference data. */
		if (!first && audio_master && CONFIG_VIDEO_PLAYER_LATE_MS &&
		    audio_elapsed_us() - delay_us > CONFIG_VIDEO_PLAYER_LATE_MS * 1000LL) {
			stats->late_dropped++;
			rc = decoder_recycle(&pic);
			if (rc) {
				return rc;
			}
			continue;
		}
		if (clock->resumed) {
			out.has_previous = false;
			clock->resumed = false;
		}
		out.pending = pic;
		rc = present_submit(&pic, stats->parallel);
		if (rc) {
			return rc;
		}
		if (!stats->parallel) {
			rc = complete_frame(&out, stats, start);
			if (rc) {
				return rc;
			}
		}
	}
	if (clock->started) {
		rc = wait_control(clock, edit_end - out.segment_start_us,
				  target, audio_master, true);
		if (rc) {
			return rc;
		}
	}
	rc = wait_audio_tail(clock, target, audio_master);
	if (rc) {
		return rc;
	}
	if (audio_master) {
		publish(stats, start);
	}
	return clock->started ? 0 : -EBADMSG;
}

static int play_file(struct progress *stats, int64_t start)
{
	struct fs_dirent entry;
	int rc = fs_stat(path, &entry);

	if (rc) {
		return rc;
	}
	int count = mp4_reader_open(&demux, &file.file, entry.size, &stopping);

	if (count < 0) {
		return count;
	}
	int video_id = -1;
	int audio_id = -1;

	for (int i = 0; i < count; i++) {
		const struct mp4_track *track = mp4_track_get(&demux, i);

		if (!track) {
			continue;
		}
		if (track->codec == MP4_AVC && video_id < 0) {
			video_id = i;
		} else if (track->codec == MP4_AAC && audio_id < 0) {
			audio_id = i;
		}
	}
	if (video_id < 0) {
		return -ENOTSUP;
	}
	const struct mp4_track *track = mp4_track_get(&demux, video_id);

	if (!track->timescale || !track->samples) {
		return -EBADMSG;
	}
	if (media_validate_time(track)) {
		return -EOVERFLOW;
	}
	if (audio_id >= 0) {
		const struct mp4_track *audio_track = mp4_track_get(&demux, audio_id);

		if (!audio_device_ready()) {
			audio_id = -1;
		} else {
			rc = audio_validate_track(audio_track);
			if (rc) {
				stats->audio_error = rc;
				return rc;
			}
		}
	}
	int64_t end_us = track_edit_end_us(track);

	if (end_us <= 0 || end_us > (int64_t)INT32_MAX * 1000LL) {
		return -EOVERFLOW;
	}
	stats->duration_ms = DIV_ROUND_UP((uint64_t)end_us, 1000ULL);
	stats->samples = track->samples;
	stats->width = track->width;
	stats->height = track->height;
	publish(stats, start);
	struct timeline empty = {0};
	int32_t target;

	rc = wait_control(&empty, 0, &target, false, false);
	while (rc == 1) {
		rc = play_segment((unsigned int)video_id, audio_id, entry.size, stats, start,
				  &target);
		/* Snapshot the producer and DMA counters before teardown clears them. */
		publish(stats, start);
		int cleanup = close_stream();

		if (cleanup) {
			return cleanup;
		}
	}
	return rc;
}

static void worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		k_sem_take(&job, K_FOREVER);
		int64_t start = k_uptime_get();
		struct progress stats = {0};
		int rc = close_stream();

		if (!rc) {
			rc = video_file_open(&file, path);
		}
		if (!rc) {
			rc = play_file(&stats, start);
			int cleanup = video_file_close(&file);

			if (!rc) {
				rc = cleanup;
			}
		}
		int cleanup = close_stream();

		if (!rc) {
			rc = cleanup;
		}
		if (rc && rc != -ECANCELED) {
			LOG_ERR("Playback of %s failed (%d), frames=%u audio=%u", path, rc,
				stats.frames, stats.audio_frames);
		}
		stats.result = rc;
		stats.elapsed_ms = k_uptime_get() - start;
		k_mutex_lock(&lock, K_FOREVER);
		status = stats;
		running = false;
		paused = false;
		k_mutex_unlock(&lock);
	}
}

K_THREAD_DEFINE(playback, 8192, worker, NULL, NULL, NULL, 7, 0, 0);

int player_start(const char *name, int32_t ms)
{
	if (!name || name[0] != '/' || ms < 0 || strlen(name) >= sizeof(path)) {
		return -EINVAL;
	}
	k_mutex_lock(&lock, K_FOREVER);
	if (running) {
		k_mutex_unlock(&lock);
		return -EBUSY;
	}
	k_sem_reset(&wake);
	atomic_clear(&stopping);
	strcpy(path, name);
	seek_ms = ms;
	status = (struct progress){0};
	paused = false;
	audio_set_paused(false);
	running = true;
	k_mutex_unlock(&lock);
	k_sem_give(&job);
	return 0;
}

int player_control(enum command op, int32_t ms)
{
	int rc = 0;

	k_mutex_lock(&lock, K_FOREVER);
	if (!running || atomic_get(&stopping)) {
		rc = -EALREADY;
	} else if (op == PLAYER_STOP) {
		atomic_set(&stopping, 1);
	} else if (op == PLAYER_PAUSE || op == PLAYER_RESUME) {
		paused = op == PLAYER_PAUSE;
		audio_set_paused(paused);
	} else if (op == PLAYER_SEEK) {
		if (ms < 0 || (status.duration_ms && (uint64_t)ms >= status.duration_ms)) {
			rc = -ERANGE;
		} else {
			seek_ms = ms;
		}
	} else {
		rc = -EINVAL;
	}
	if (!rc) {
		k_sem_give(&wake);
	}
	k_mutex_unlock(&lock);
	return rc;
}

struct progress player_status(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct progress snapshot = status;

	snapshot.playing = running;
	snapshot.paused = paused;
	k_mutex_unlock(&lock);
	return snapshot;
}
