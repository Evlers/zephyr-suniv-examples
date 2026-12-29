/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Asynchronous MP4 playback and presentation clock.
 */

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/logging/log.h>
#include <zephyr/media/container/mp4.h>

#include "video_common.h"
#include "video_file.h"
#include "mp4_player.h"
#include "mp4_reader.h"
#include "mp4_video.h"

LOG_MODULE_REGISTER(video_mp4);

static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(job, 0, 1);
static K_SEM_DEFINE(wake, 0, 1);
static struct playback_stats status;
static bool running, paused;
static enum mp4_mode mode;
static atomic_t stopping;
static int32_t seek_ms;
static uint64_t duration_ms;
static char path[160];

static union mp4_workspace work;
static struct video_file source;

static void account(struct mp4_cost *cost, uint32_t us)
{
	cost->total_us += us;
	cost->count++;
	cost->max_us = MAX(cost->max_us, us);
}

static uint32_t elapsed_us(uint32_t begin)
{
	return k_cyc_to_us_floor32(k_cycle_get_32() - begin);
}

struct timeline {
	uint32_t last_cycle;
	bool resumed;
	int64_t first_pts, last_pts;
	uint64_t elapsed_cycles;
	uint32_t edge, last_refresh;
	uint32_t outstanding, shown;
};

/* Use the first displayed VBLANK as the media epoch. Accumulate unsigned
 * deltas so a 32-bit cycle counter can wrap during long playback. Submit in
 * the scan preceding the nearest VBLANK, past the current shadow latch.
 */
static int presentation_due(struct timeline *clock, uint64_t pts_us)
{
	struct suniv_display_stats panel;

	suniv_display_get_stats(video_display_dev(), &panel);
	clock->elapsed_cycles += (uint32_t)(panel.last_vsync_cycle - clock->edge);
	clock->edge = panel.last_vsync_cycle;
	uint32_t period = panel.vsync_period_cycles;

	uint32_t age = k_cycle_get_32() - clock->edge;

	if (age > k_ms_to_cyc_ceil32(CONFIG_DISPLAY_SUNIV_VSYNC_TIMEOUT_MS)) {
		return -ETIMEDOUT;
	}
	if (!period || period > k_ms_to_cyc_ceil32(100)) {
		return 1;
	}
	if (k_us_to_cyc_floor64(pts_us) > clock->elapsed_cycles + period + period / 2U) {
		return 0;
	}
	return age >= k_us_to_cyc_ceil32(1000);
}

/* A seek invalidates the current picture, including one waiting for its PTS. */
static int wait_control(struct timeline *clock, uint64_t pts_us, int32_t *target)
{
	for (;;) {
		k_mutex_lock(&lock, K_FOREVER);
		bool hold = paused;
		*target = seek_ms;
		seek_ms = -1;
		k_mutex_unlock(&lock);
		if (atomic_get(&stopping)) {
			return -ECANCELED;
		}
		if (*target >= 0) {
			return 1;
		}
		if (hold) {
			k_sem_take(&wake, K_FOREVER);
			if (clock->shown) {
				struct suniv_display_stats panel;

				suniv_display_get_stats(video_display_dev(), &panel);
				clock->edge = panel.last_vsync_cycle;
				clock->resumed = true;
			}
			continue;
		}
		if (!pts_us) {
			return 0;
		}
		int due = presentation_due(clock, pts_us);

		if (due) {
			return due < 0 ? due : 0;
		}
		/* Wake on a control request or at the next tick, without adding
		 * a second tick when the scheduler rounds a relative timeout.
		 */
#if defined(CONFIG_TIMEOUT_64BIT)
		k_sem_take(&wake, K_TIMEOUT_ABS_TICKS(k_uptime_ticks() + 1));
#else
		k_sem_take(&wake, K_TICKS(1));
#endif
	}
}

static void publish(struct playback_stats *stats, int64_t start)
{
	stats->elapsed_ms = k_uptime_get() - start;
	k_mutex_lock(&lock, K_FOREVER);
	status = *stats;
	k_mutex_unlock(&lock);
}

static int play_track(unsigned int id, struct playback_stats *stats, int64_t start)
{
	const struct mp4_track *track = mp4_track_get(&work, id);
	struct timeline clock = {0};
	int32_t target;
	int64_t seek_start = 0;
	int rc = wait_control(&clock, 0, &target);
	uint32_t index = 0;

	stats->samples = track->samples;
	k_mutex_lock(&lock, K_FOREVER);
	if (track->duration && track->duration <= (UINT64_MAX - track->timescale) / 1000) {
		duration_ms = (track->duration * 1000 + track->timescale - 1) / track->timescale;
	}
	k_mutex_unlock(&lock);
	for (;;) {
		if (rc < 0) {
			return rc;
		}
		if (rc == 1) {
			seek_start = k_uptime_get();
			mp4_reader_stop();
			rc = mp4_seek_sync(&work, id, (uint64_t)target * track->timescale / 1000,
					   &index);
			if (rc) {
				return rc;
			}
			rc = mp4_video_reset(track, mode, &stats->writeback);
			if (rc) {
				return rc;
			}
			clock = (struct timeline){0};
			stats->first = index;
			stats->pages = mp4_page_reads(&work);
			mp4_reader_start(id, index, track->samples);
			stats->seek_ms = 0;
			publish(stats, start);
		}
		const struct mp4_packet *packet = NULL;
		struct mp4_picture picture;
		bool drain = index == track->samples;

		uint32_t before = k_cycle_get_32();
		if (!drain) {
			rc = mp4_reader_next(&packet);
			account(&stats->stall, elapsed_us(before));
			if (rc) {
				return rc;
			}
			account(&stats->index, packet->index_us);
			account(&stats->read, packet->read_us);
			stats->pages = packet->pages;
			++index;
		}
		before = k_cycle_get_32();
		rc = mp4_video_decode(packet, &picture);
		if (packet) {
			mp4_reader_release();
		}
		if (drain && rc == -ENODATA) {
			return clock.outstanding ? -EBADMSG : 0;
		}
		if (rc) {
			return rc;
		}
		if (picture.discarded) {
			if (drain || picture.discarded != clock.outstanding) {
				return -EBADMSG;
			}
			clock.outstanding = 0;
			stats->discarded += picture.discarded;
		}
		if (!drain) {
			clock.outstanding++;
		}
		uint32_t decode_us = elapsed_us(before);
		if (!drain) {
			account(&stats->decode, decode_us - MIN(decode_us, picture.wb_us));
		}
		if (picture.wb_us) {
			account(&stats->wb, picture.wb_us);
		}
		if (picture.ready) {
			if (!clock.shown) {
				clock.first_pts = picture.pts;
				stats->seek_ms = k_uptime_get() - seek_start;
			} else if (picture.pts < clock.last_pts) {
				return -EBADMSG;
			}
			clock.last_pts = picture.pts;
			uint64_t delta = (uint64_t)picture.pts - (uint64_t)clock.first_pts;
			if (delta > (uint64_t)INT32_MAX * track->timescale / 1000) {
				return -EOVERFLOW;
			}
			uint64_t delay = 0;
			if (mode == MP4_PLAY) {
				delay = (delta / track->timescale) * 1000000U +
					(delta % track->timescale) * 1000000U / track->timescale;
			}
			before = k_cycle_get_32();
			rc = wait_control(&clock, delay, &target);
			if (rc) {
				continue;
			}
			if (!clock.resumed) {
				account(&stats->pace, elapsed_us(before));
			}
			before = k_cycle_get_32();
			rc = mp4_video_output(mode == MP4_CHECK ? &stats->crc : NULL);
			if (rc) {
				return rc;
			}
			uint32_t now = k_cycle_get_32();
			account(&stats->output, k_cyc_to_us_floor32(now - before));
			if (clock.shown && !clock.resumed) {
				account(&stats->interval,
					k_cyc_to_us_floor32(now - clock.last_cycle));
			}
			if (mode != MP4_CHECK) {
				struct suniv_display_stats panel;

				suniv_display_get_stats(video_display_dev(), &panel);
				uint32_t gap = panel.vsync_count - clock.last_refresh;

				if (!clock.shown) {
					clock.edge = panel.last_vsync_cycle;
				} else if (!clock.resumed && gap) {
					stats->refresh_gaps[MIN(gap, 3U) - 1U]++;
				}
				clock.last_refresh = panel.vsync_count;
			}
			clock.last_cycle = now;
			clock.resumed = false;
			clock.outstanding--;
			++clock.shown;
			++stats->frames;
			publish(stats, start);
		}
		rc = wait_control(&clock, 0, &target);
	}
}

static int play_file(struct playback_stats *stats, int64_t start, const char **stage)
{
	struct fs_dirent file;
	int rc = fs_stat(path, &file);
	if (rc) {
		return rc;
	}
	*stage = "parse MP4";
	rc = mp4_reader_open(&work, &source.file, file.size, &stopping);
	if (rc < 0) {
		return rc;
	}
	stats->tracks = rc;
	stats->open_pages = mp4_page_reads(&work);
	stats->open_ms = k_uptime_get() - start;
	for (unsigned int i = 0; i < stats->tracks; ++i) {
		if (mp4_track_get(&work, i)->codec == MP4_AVC) {
			*stage = "prepare display";
			rc = mode == MP4_CHECK ? 0 : display_blanking_off(video_display_dev());
			if (!rc) {
				*stage = "play AVC";
				rc = play_track(i, stats, start);
				mp4_reader_stop();
			}
			int cleanup = mp4_video_detach();
			if (!rc) {
				*stage = "release display";
			}
			return rc ? rc : cleanup;
		}
	}
	*stage = "no H.264/AVC (avc1) video track, HEVC/H.265 is unsupported";
	return -ENOTSUP;
}

static void worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	for (;;) {
		k_sem_take(&job, K_FOREVER);
		int64_t start = k_uptime_get();
		struct playback_stats stats = {.mode = mode};
		const char *stage = "initialize VE/display";
		int rc = -ENODEV;
		if (device_is_ready(video_ve_dev()) && device_is_ready(video_display_dev())) {
			stage = "open file";
			rc = video_file_open(&source, path);
		}
		if (!rc) {
			rc = play_file(&stats, start, &stage);
			int cleanup = video_file_close(&source);
			if (!rc) {
				stage = "close file";
				rc = cleanup;
			}
		}
		if (rc && rc != -ECANCELED) {
			LOG_ERR("%s: %s (%d), frames=%u", path, stage, rc, stats.frames);
		}
		stats.result = rc;
		stats.elapsed_ms = k_uptime_get() - start;
		if (stats.tracks) {
			stats.pages = mp4_page_reads(&work);
		}
		k_mutex_lock(&lock, K_FOREVER);
		status = stats;
		running = false;
		video_output_release();
		k_mutex_unlock(&lock);
	}
}

K_THREAD_DEFINE(mp4_worker, 8192, worker, NULL, NULL, NULL, 7, 0, 0);

int mp4_player_start(const char *filename, enum mp4_mode requested, int32_t target)
{
	if ((unsigned int)requested > MP4_CHECK || !filename || filename[0] != '/' || target < 0 ||
	    strlen(filename) >= sizeof(path)) {
		return -EINVAL;
	}
	k_mutex_lock(&lock, K_FOREVER);
	if (running || !video_output_claim()) {
		k_mutex_unlock(&lock);
		return -EBUSY;
	}
	k_sem_reset(&wake);
	atomic_clear(&stopping);
	status = (struct playback_stats){0};
	strcpy(path, filename);
	seek_ms = target;
	duration_ms = 0;
	paused = false;
	mode = requested;
	running = true;
	k_mutex_unlock(&lock);
	k_sem_give(&job);
	return 0;
}

int mp4_player_request(enum mp4_request request, int32_t target)
{
	int rc = 0;
	k_mutex_lock(&lock, K_FOREVER);
	if (!running || atomic_get(&stopping)) {
		rc = -EALREADY;
	} else if (request == MP4_STOP) {
		atomic_set(&stopping, 1);
	} else if (request == MP4_PAUSE || request == MP4_RESUME) {
		paused = request == MP4_PAUSE;
	} else if (request == MP4_SEEK && mode == MP4_PLAY && target >= 0) {
		if (duration_ms && (uint64_t)target >= duration_ms) {
			rc = -ERANGE;
		} else {
			seek_ms = target;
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

struct playback_stats mp4_player_status(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct playback_stats snapshot = status;
	snapshot.running = running;
	snapshot.paused = paused;
	k_mutex_unlock(&lock);
	return snapshot;
}
