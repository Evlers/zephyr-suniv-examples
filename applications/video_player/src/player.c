/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single-owner MP4 playback worker and presentation clock.
 */

#include <errno.h>
#include <string.h>
#include <zephyr/logging/log.h>
#include "player.h"
#include "video_file.h"
#include "mp4_reader.h"

LOG_MODULE_REGISTER(video_player);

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
	int64_t first_pts, last_pts;
};

static void publish(struct progress *stats, int64_t start)
{
	stats->elapsed_ms = k_uptime_get() - start;
	k_mutex_lock(&lock, K_FOREVER);
	status = *stats;
	k_mutex_unlock(&lock);
}

static uint64_t to_ms(uint64_t ticks, uint32_t scale)
{
	return ticks / scale * 1000U + (ticks % scale) * 1000U / scale;
}

/* Return one to restart at a sync sample. The pause interval never
 * advances the media clock. A seek while paused is applied on resume.
 */
static int wait_control(struct timeline *clock, uint64_t pts_us, int32_t *target)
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
		if (hold) {
			k_sem_take(&wake, K_FOREVER);
			if (clock->started) {
				uint32_t period = 0;

				clock->edge = screen_edge(&period);
				clock->resumed = true;
			}
			continue;
		}
		if (!clock->started || !pts_us) {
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
		if (k_us_to_cyc_floor64(pts_us) <= clock->cycles + period + period / 2U &&
		    age >= k_us_to_cyc_ceil32(1000)) {
			return 0;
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
};

/* A DEFE write-back owns its source only until completion. Direct scanout
 * keeps it for another frame. In either case the decode worker alone returns
 * the lease, after the corresponding display commit has been acknowledged.
 */
static int complete_frame(struct output_state *out, struct progress *stats, uint32_t scale,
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
	stats->position_ms = out->pending.pts > 0 ? to_ms(out->pending.pts, scale) : 0;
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

static int play_segment(unsigned int id, struct progress *stats, int64_t start, int32_t *target)
{
	const struct mp4_track *track = mp4_track_get(&demux, id);
	struct output_state out = {0};
	struct timeline *clock = &out.clock;
	uint32_t index;
	int rc = mp4_seek_sync(&demux, id, (uint64_t)*target * track->timescale / 1000U, &index);
	if (rc) {
		return rc;
	}
	rc = decoder_open(track);
	if (rc) {
		return rc;
	}
	rc = screen_open(track->width, track->height, &stats->writeback);
	if (rc) {
		return rc;
	}
	stats->first = index;
	stats->parallel = IS_ENABLED(CONFIG_VIDEO_PLAYER_PIPELINE) && stats->writeback;
	publish(stats, start);
	mp4_reader_start(id, index, track->samples);
	bool draining = false;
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
			rc = complete_frame(&out, stats, track->timescale, start);
			if (rc) {
				return rc;
			}
		}
		rc = wait_control(clock, 0, target);
		if (rc) {
			return rc;
		}

		struct picture pic;
		rc = decoder_next(&pic);
		if (rc == -EAGAIN && !draining) {
			continue;
		}
		if (rc == -ENODATA && draining) {
			return clock->started ? 0 : -EBADMSG;
		}
		if (rc) {
			return rc;
		}
		if (!clock->started) {
			clock->first_pts = pic.pts;
		} else if (pic.pts < clock->last_pts) {
			return -EBADMSG;
		}
		uint64_t delta = (uint64_t)pic.pts - (uint64_t)clock->first_pts;
		if (delta > (uint64_t)INT32_MAX * track->timescale / 1000U) {
			return -EOVERFLOW;
		}
		uint64_t delay = delta / track->timescale * 1000000U +
				 (delta % track->timescale) * 1000000U / track->timescale;
		rc = wait_control(clock, delay, target);
		if (rc) {
			return rc;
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
			rc = complete_frame(&out, stats, track->timescale, start);
			if (rc) {
				return rc;
			}
		}
	}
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
	for (int i = 0; i < count; i++) {
		const struct mp4_track *track = mp4_track_get(&demux, i);
		if (!track || track->codec != MP4_AVC) {
			continue;
		}
		if (!track->timescale || !track->samples) {
			return -EBADMSG;
		}
		if (track->duration > (uint64_t)INT32_MAX * track->timescale / 1000U) {
			return -EOVERFLOW;
		}
		stats->duration_ms = DIV_ROUND_UP(track->duration * 1000U, track->timescale);
		stats->samples = track->samples;
		stats->width = track->width;
		stats->height = track->height;
		publish(stats, start);
		struct timeline empty = {0};
		int32_t target;
		rc = wait_control(&empty, 0, &target);
		while (rc == 1) {
			rc = play_segment(i, stats, start, &target);
			int cleanup = close_stream();
			if (cleanup) {
				return cleanup;
			}
		}
		return rc;
	}
	return -ENOTSUP;
}

static void worker(void *a, void *b, void *c)
{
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
		if (rc && rc != -ECANCELED) {
			LOG_ERR("Playback of %s failed (%d), frames=%u", path, rc, stats.frames);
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
