/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MJPEG playback shell commands.
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/video/suniv_ve.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#if defined(CONFIG_USBH_MSC_DISK)
#include <zephyr/usb/class/usbh_msc.h>
#endif

#include "media_volume.h"
#include "mjpeg_player.h"
#include "mjpeg_streams.h"
#include "video_common.h"

static int mjpeg_start_job(const struct shell *sh, const struct mjpeg_job *job)
{
	struct suniv_ve_info info;
	int ret;

	if (!device_is_ready(video_display_dev())) {
		shell_error(sh, "display is not ready");
		return -ENODEV;
	}
	/* Also catch a failed runtime reset on an initialized device. */
	ret = suniv_ve_get_info(video_ve_dev(), &info);
	if (ret != 0) {
		shell_error(sh, "VE unavailable: %d", ret);
		return ret;
	}

	ret = mjpeg_player_init();
	if (ret != 0 && ret != -EALREADY) {
		shell_error(sh, "worker init failed: %d", ret);
		return ret;
	}

	ret = mjpeg_player_start(job);
	if (ret == -EBUSY) {
		shell_error(sh, "Video output busy, stop playback first");
	}
	return ret;
}

static int mjpeg_parse_job_args(const struct shell *sh, size_t argc,
				char **argv, size_t first_opt,
				struct mjpeg_job *job)
{
	for (size_t i = first_opt; i < argc; i += 2U) {
		const char *key = argv[i];
		char *end = NULL;
		unsigned long value;

		if (i + 1U >= argc) {
			shell_error(sh, "missing value for %s", key);
			return -EINVAL;
		}
		value = strtoul(argv[i + 1U], &end, 0);
		if (end == argv[i + 1U] || *end != '\0') {
			shell_error(sh, "invalid value for %s: %s", key,
				    argv[i + 1U]);
			return -EINVAL;
		}
		if (strcmp(key, "layer") == 0) {
			if (value > 3UL) {
				shell_error(sh, "layer must be 0..3");
				return -EINVAL;
			}
			job->layer = (uint8_t)value;
		} else if (strcmp(key, "fps") == 0) {
			if (value > 120UL) {
				shell_error(sh, "fps must be 0..120 (0 = unpaced)");
				return -EINVAL;
			}
			job->fps = (uint16_t)value;
		} else if (strcmp(key, "loops") == 0) {
			if (value > 100000UL) {
				shell_error(sh, "loops must be 0..100000 (0 = infinite)");
				return -EINVAL;
			}
			job->loops = (uint32_t)value;
		} else {
			shell_error(sh, "unknown option: %s", key);
			return -EINVAL;
		}
	}

	return 0;
}

static int mjpeg_find_stream(const char *arg)
{
	unsigned long index;
	char *end = NULL;

	index = strtoul(arg, &end, 0);
	if (end != arg && *end == '\0') {
		if (index < mjpeg_test_stream_count) {
			return (int)index;
		}
		return -EINVAL;
	}
	for (size_t i = 0U; i < mjpeg_test_stream_count; i++) {
		if (strcmp(mjpeg_test_streams[i].name, arg) == 0) {
			return (int)i;
		}
	}
	return -EINVAL;
}

static int cmd_mjpeg_list(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "Built-in MJPEG streams (raw concatenated JPEG frames):");
	for (size_t i = 0U; i < mjpeg_test_stream_count; i++) {
		const struct mjpeg_test_stream *s = &mjpeg_test_streams[i];

		shell_print(sh,
			    "%u: %s (%u bytes, frames=%u, errors=%u) - %s",
			    (unsigned int)i, s->name, (unsigned int)s->size,
			    (unsigned int)s->expected_frames,
			    (unsigned int)s->expected_errors,
			    s->description);
	}
#if defined(CONFIG_USBH_MSC_DISK)
	shell_print(sh, "FAT: /USB: (USB host MSC)");
#elif defined(CONFIG_FILE_SYSTEM) && defined(CONFIG_FAT_FILESYSTEM_ELM)
	shell_print(sh, "FAT: /SD:");
#elif defined(CONFIG_FILE_SYSTEM)
	shell_print(sh, "file system built; volume depends on the mount points");
#else
	shell_print(sh, "file playback needs fat_sd.conf or usb_host.conf; "
		       "built-in streams work without storage");
#endif
	return 0;
}

static int cmd_mjpeg_play(const struct shell *sh, size_t argc, char **argv)
{
	struct mjpeg_job job = {
		.source = MJ_SRC_EMBEDDED,
		.stream_index = 0U,
		.layer = 0U,
		.fps = MJPEG_DEFAULT_FPS,
		.loops = 0U,
	};
	int index;
	int ret;

	if (argc < 2U) {
		shell_error(sh, "usage: ve_mjpeg play <stream> [layer N] "
			    "[fps N] [loops N]");
		return -EINVAL;
	}
	index = mjpeg_find_stream(argv[1]);
	if (index < 0) {
		shell_error(sh, "unknown stream: %s (use 've_mjpeg list')",
			    argv[1]);
		return -EINVAL;
	}
	job.stream_index = (uint8_t)index;
	ret = mjpeg_parse_job_args(sh, argc, argv, 2U, &job);
	if (ret != 0) {
		return ret;
	}
	ret = mjpeg_start_job(sh, &job);
	if (ret != 0) {
		return ret;
	}
	shell_print(sh,
		    "started %s: layer=%u fps=%u loops=%u (0=infinite)",
		    mjpeg_test_streams[index].name, (unsigned int)job.layer,
		    (unsigned int)job.fps, (unsigned int)job.loops);
	return 0;
}

static int cmd_mjpeg_file(const struct shell *sh, size_t argc, char **argv)
{
	struct mjpeg_job job = {
		.source = MJ_SRC_FILE,
		.layer = 0U,
		.fps = MJPEG_DEFAULT_FPS,
		.loops = 0U,
	};

	if (argc < 2U) {
		shell_error(sh, "usage: ve_mjpeg file <path> [layer N] "
			    "[fps N] [loops N]");
		return -EINVAL;
	}
#if !defined(CONFIG_FILE_SYSTEM)
	ARG_UNUSED(argv);
	ARG_UNUSED(job);
	shell_error(sh, "file playback is not built; use fat_sd.conf or usb_host.conf");
	return -ENOTSUP;
#else
	int ret;

	if (strlen(argv[1]) >= sizeof(job.path)) {
		shell_error(sh, "path too long (max %u)",
			    (unsigned int)(sizeof(job.path) - 1U));
		return -EINVAL;
	}
	strcpy(job.path, argv[1]);
	ret = mjpeg_parse_job_args(sh, argc, argv, 2U, &job);
	if (ret != 0) {
		return ret;
	}
	ret = mjpeg_start_job(sh, &job);
	if (ret != 0) {
		return ret;
	}
	shell_print(sh,
		    "started file %s: layer=%u fps=%u loops=%u (0=infinite)",
		    job.path, (unsigned int)job.layer,
		    (unsigned int)job.fps, (unsigned int)job.loops);
	return 0;
#endif
}

static int cmd_mjpeg_stop(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	switch (mjpeg_player_request_stop()) {
	case MJ_STOP_IDLE:
		shell_print(sh, "MJPEG playback is not running");
		break;
	case MJ_STOP_STOPPING:
		shell_print(sh, "MJPEG playback already stopping");
		break;
	case MJ_STOP_REQUESTED:
		shell_print(sh, "stop requested");
		break;
	}
	return 0;
}

static int cmd_mjpeg_status(const struct shell *sh, size_t argc,
			    char **argv)
{
	struct mjpeg_stats *stats = mjpeg_player_stats();
	struct mjpeg_job job = mjpeg_player_job();
	struct mjpeg_timing_snapshot timing;
	enum mjpeg_state state = mjpeg_player_state();
	uint32_t started = (uint32_t)atomic_get(&stats->started_ms);
	uint32_t ended = (uint32_t)atomic_get(&stats->ended_ms);
	uint32_t now = k_uptime_get_32();
	uint32_t elapsed_ms = 0U;
	uint32_t presented;
	uint32_t decoded;
	uint32_t err = (uint32_t)atomic_get(&stats->last_error);
	const char *state_name = "idle";

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (started == 0U && state == MJ_IDLE) {
		shell_print(sh, "state=idle (no MJPEG job started)");
		return 0;
	}

	mjpeg_stats_snapshot(stats, &timing);
	presented = timing.frames_presented;
	decoded = timing.frames_decoded;

	if (state == MJ_RUNNING) {
		state_name = "running";
	} else if (state == MJ_STOPPING) {
		state_name = "stopping";
	}
	if (started != 0U) {
		uint32_t end = (state == MJ_IDLE && ended != 0U) ? ended : now;

		elapsed_ms = end - started;
	}

	if (job.source == MJ_SRC_EMBEDDED &&
	    job.stream_index < mjpeg_test_stream_count) {
		shell_print(sh, "state=%s source=embedded stream=%s layer=%u "
			    "fps=%u loops=%u/%u", state_name,
			    mjpeg_test_streams[job.stream_index].name,
			    (unsigned int)job.layer, (unsigned int)job.fps,
			    (unsigned int)atomic_get(&stats->loops_done),
			    (unsigned int)job.loops);
	} else {
		shell_print(sh, "state=%s source=%s path=%s layer=%u fps=%u "
			    "loops=%u/%u", state_name,
			    job.source == MJ_SRC_FILE ? "file" : "embedded",
			    job.path, (unsigned int)job.layer,
			    (unsigned int)job.fps,
			    (unsigned int)atomic_get(&stats->loops_done),
			    (unsigned int)job.loops);
	}

	shell_print(sh,
		    "frames decoded=%u presented=%u decode_errors=%u "
		    "truncated=%u malformed=%u oversize=%u resyncs=%u "
		    "skipped=%u display_errors=%u io_errors=%u",
		    decoded, presented,
		    (unsigned int)atomic_get(&stats->decode_errors),
		    (unsigned int)atomic_get(&stats->truncated_frames),
		    (unsigned int)atomic_get(&stats->malformed_frames),
		    (unsigned int)atomic_get(&stats->oversize_frames),
		    (unsigned int)atomic_get(&stats->resyncs),
		    (unsigned int)atomic_get(&stats->skipped_bytes),
		    (unsigned int)atomic_get(&stats->display_errors),
		    (unsigned int)atomic_get(&stats->io_errors));
	shell_print(sh,
		    "last: %ux%u %s -> %s stride=%u luma=%u chroma=%u "
		    "decode_us=%u error=%d",
		    (unsigned int)atomic_get(&stats->last_width),
		    (unsigned int)atomic_get(&stats->last_height),
		    video_subsampling_name((uint8_t)atomic_get(&stats->last_subsampling)),
		    video_output_name((uint8_t)atomic_get(&stats->last_output)),
		    (unsigned int)atomic_get(&stats->last_stride),
		    (unsigned int)atomic_get(&stats->last_luma),
		    (unsigned int)atomic_get(&stats->last_chroma),
		    (unsigned int)atomic_get(&stats->last_decode_us),
		    (int)err);

	if (elapsed_ms > 0U && presented > 0U) {
		uint64_t rate_x10 =
			((uint64_t)presented * 10000ULL) / elapsed_ms;
		uint32_t avg_us = decoded > 0U ?
			(uint32_t)(timing.total_decode_us / decoded) : 0U;
		uint32_t reads = timing.read_count;
		uint32_t avg_read_us = reads > 0U ?
			(uint32_t)(timing.total_read_us / reads) : 0U;
		uint32_t avg_present_us = presented > 0U ?
			(uint32_t)(timing.total_present_us / presented) : 0U;
		uint32_t scans = timing.scan_count;
		uint32_t avg_scan_us = scans > 0U ?
			(uint32_t)(timing.total_scan_us / scans) : 0U;
		uint32_t avg_decode_call_us = timing.decode_call_count > 0U ?
			(uint32_t)(timing.total_decode_call_us /
				   timing.decode_call_count) : 0U;

		shell_print(sh,
			    "timing: elapsed_ms=%u fps_x10=%u avg_decode_us=%u "
			    "avg_read_us=%u avg_present_us=%u",
			    elapsed_ms, (unsigned int)rate_x10, avg_us,
			    avg_read_us, avg_present_us);
		shell_print(sh,
			    "trace: avg_scan_us=%u avg_decode_call_us=%u "
			    "reads=%u read_kb=%llu scans=%u",
			    avg_scan_us, avg_decode_call_us,
			    (unsigned int)reads,
			    (unsigned long long)(timing.total_read_bytes / 1024ULL),
			    (unsigned int)scans);
	} else {
		shell_print(sh, "timing: elapsed_ms=%u", elapsed_ms);
	}

	return 0;
}

#if defined(CONFIG_USBH_MSC_DISK)
#define MJPEG_BENCH_SS 512U
#define MJPEG_BENCH_BLOCKS 64U

static int mjpeg_bench_locked(const struct shell *sh, size_t argc,
			      char **argv, uint8_t *buf, size_t buf_size)
{
	struct usbh_msc_info info;
	unsigned long blocks = 32UL;
	unsigned long iters = 8UL;
	uint32_t lba;
	uint32_t total_us = 0U;
	int ret;

	if (argc > 3U) {
		shell_error(sh, "usage: ve_mjpeg bench [blocks] [iters]");
		return -EINVAL;
	}
	for (size_t i = 1U; i < argc; i++) {
		char *end;
		unsigned long value = strtoul(argv[i], &end, 0);

		if (end == argv[i] || *end != '\0') {
			return -EINVAL;
		}
		if (i == 1U) {
			blocks = value;
		} else {
			iters = value;
		}
	}
	if (blocks == 0U ||
	    blocks > MJPEG_BENCH_BLOCKS ||
	    iters == 0U || iters > 1000U) {
		shell_error(sh, "blocks 1..%u, iters 1..1000",
			    MJPEG_BENCH_BLOCKS);
		return -EINVAL;
	}
	if ((size_t)blocks * MJPEG_BENCH_SS > buf_size) {
		shell_error(sh, "scratch buffer too small");
		return -ENOSPC;
	}
	ret = usbh_msc_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "USB MSC device not ready: %d", ret);
		return ret;
	}
	if (info.block_size != MJPEG_BENCH_SS) {
		shell_error(sh, "unsupported block size %u",
			    (unsigned int)info.block_size);
		return -ENOTSUP;
	}
	if (blocks > info.block_count) {
		shell_error(sh, "disk has only %u blocks",
			    (unsigned int)info.block_count);
		return -EINVAL;
	}
	lba = (info.block_count - blocks) / 2U;

	for (unsigned long i = 0U; i < iters; i++) {
		uint32_t t0 = k_cycle_get_32();

		ret = usbh_msc_read_blocks_checked(info.media_id, lba, buf,
						   buf_size, (uint32_t)blocks);
		total_us += video_cycles_to_us(k_cycle_get_32() - t0);
		if (ret != 0) {
			shell_error(sh, "read failed at iter %lu: %d", i, ret);
			return ret;
		}
		lba += blocks;
		if (lba > info.block_count - blocks) {
			lba = 0U;
		}
	}

	{
		uint64_t total_bytes =
			(uint64_t)blocks * MJPEG_BENCH_SS * iters;
		uint32_t kb_per_s = total_us > 0U ?
			(uint32_t)(total_bytes * 1000ULL / total_us) : 0U;

		shell_print(sh,
			    "bench: %lu blocks (%u KiB) x %lu iters = %u KiB "
			    "in %u us, %u KB/s, avg %u us/read",
			    blocks,
			    (unsigned int)(blocks * MJPEG_BENCH_SS / 1024U),
			    iters,
			    (unsigned int)(total_bytes / 1024ULL),
			    (unsigned int)total_us, (unsigned int)kb_per_s,
			    (unsigned int)(total_us / iters));
	}
	return 0;
}
#endif

static int cmd_mjpeg_bench(const struct shell *sh, size_t argc, char **argv)
{
#if defined(CONFIG_USBH_MSC_DISK)
	uint8_t *buf;
	size_t capacity;
	int ret;

	/* Reuse the inactive output buffer as read scratch while idle. */
	buf = mjpeg_player_acquire_output(&capacity);
	if (buf == NULL) {
		shell_error(sh, "stop playback before benchmarking");
		return -EBUSY;
	}
	ret = media_volume_acquire_usb_disk();
	if (ret == 0) {
		ret = mjpeg_bench_locked(sh, argc, argv, buf, capacity);
		media_volume_release(MEDIA_VOLUME_USB);
	} else {
		shell_error(sh, "USB disk unavailable (%d)", ret);
	}
	mjpeg_player_release_output(false);
	return ret;
#else
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_error(sh, "USB host MSC disk is not enabled");
	return -ENOTSUP;
#endif
}

SHELL_STATIC_SUBCMD_SET_CREATE(
	mjpeg_cmds,
	SHELL_CMD(list, NULL,
		  "List built-in MJPEG test streams", cmd_mjpeg_list),
	SHELL_CMD_ARG(play, NULL,
		      "Play an embedded stream: play <index|name> "
		      "[layer N] [fps N] [loops N]",
		      cmd_mjpeg_play, 2, 6),
	SHELL_CMD_ARG(file, NULL,
		      "Play a raw MJPEG file: file <path> "
		      "[layer N] [fps N] [loops N]",
		      cmd_mjpeg_file, 2, 6),
	SHELL_CMD(stop, NULL, "Request MJPEG playback stop", cmd_mjpeg_stop),
	SHELL_CMD(status, NULL, "Show MJPEG playback status/statistics",
		  cmd_mjpeg_status),
	SHELL_CMD_ARG(bench, NULL,
		      "Benchmark raw USB MSC reads: bench [blocks] [iters]",
		      cmd_mjpeg_bench, 1, 2),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(ve_mjpeg, &mjpeg_cmds,
		   "VE MJPEG continuous playback commands", NULL);
