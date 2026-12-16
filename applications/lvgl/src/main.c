/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * LVGL official demo on the Evlers Reel RGB panel and GT911 touch.  The demo
 * is selected at build time with the LV_Z_DEMO Kconfig choice.  CPU/FPS
 * monitoring and the LVGL shell are enabled by the application config.
 * Display attachment lives in lv_port_disp.c.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
#include <zephyr/sys/clock.h>
#include <zephyr/sys/printk.h>
#if defined(CONFIG_SHELL)
#include <zephyr/shell/shell.h>
#endif
#endif

#include <lvgl.h>
#include <lv_demos.h>
#include <lvgl_zephyr.h>

#include "app_watchdog.h"
#include "lv_port_disp.h"

#if defined(CONFIG_LV_Z_DEMO_BENCHMARK) && \
	defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
static int32_t bench_avg_fps = -1;

static void bench_end_cb(const lv_demo_benchmark_summary_t *summary)
{
	if (summary != NULL) {
		if (summary->valid_scene_cnt > 0) {
			bench_avg_fps = summary->total_avg_fps /
					summary->valid_scene_cnt;
		}
		lv_port_disp_capture_stats(bench_avg_fps);

		/* Setting the callback suppresses the demo's own summary screen,
		 * so display it here to keep the benchmark's normal end. */
		lv_demo_benchmark_summary_display(summary);
	}
}
#endif

static void start_demo(void)
{
#if defined(CONFIG_LV_Z_DEMO_WIDGETS)
	lv_demo_widgets();
#elif defined(CONFIG_LV_Z_DEMO_BENCHMARK)
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	lv_demo_benchmark_set_end_cb(bench_end_cb);
#endif
	lv_demo_benchmark();
#elif defined(CONFIG_LV_Z_DEMO_MUSIC)
	lv_demo_music();
#elif defined(CONFIG_LV_Z_DEMO_KEYPAD_AND_ENCODER)
	lv_demo_keypad_encoder();
#else
#error "Select one LVGL demo with the LV_Z_DEMO Kconfig choice"
#endif
}

#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
#define EXT_SCENE_MAX 20U
static const char *const ext_scene_names[EXT_SCENE_MAX] = {
	"Empty screen",
	"Moving wallpaper",
	"Single rectangle",
	"Multiple rectangles",
	"Multiple RGB images",
	"Multiple ARGB images",
	"Rotated ARGB images",
	"Multiple labels",
	"Screen sized text",
	"Multiple arcs",
	"Containers",
	"Containers with overlay",
	"Containers with opa",
	"Containers with opa_layer",
	"Containers with scrolling",
	"Widgets demo",
};

struct ext_scene_sample {
	uint32_t switches;
	uint32_t submits;
	uint32_t active_cycles;
	uint32_t overwrite;
};

static struct ext_scene_sample ext_scenes[EXT_SCENE_MAX];
static uint32_t ext_scene_prev_switches;
static uint32_t ext_scene_prev_submits;
static uint32_t ext_scene_prev_active;
static uint32_t ext_scene_prev_overwrite;
static uint32_t ext_scene_sig;
static uint32_t ext_scene_n;
static bool ext_scene_tracking;

static uint32_t ext_scene_signature(void)
{
	lv_obj_t *scr = lv_screen_active();
	uint32_t count = scr != NULL ? lv_obj_get_child_count(scr) : 0U;
	uint32_t sig = count;

	for (uint32_t i = 0U; i < count && i < 8U; i++) {
		sig = sig * 33U +
		      (uint32_t)(uintptr_t)lv_obj_get_child(scr, (int32_t)i);
	}
	return sig;
}

static void ext_scene_track_cb(lv_timer_t *timer)
{
	struct lv_port_disp_stats stats;

	ARG_UNUSED(timer);
	if (!lv_port_disp_get_stats(&stats)) {
		return;
	}

	uint32_t sig = ext_scene_signature();

	if (!ext_scene_tracking) {
		ext_scene_tracking = true;
		ext_scene_sig = sig;
		ext_scene_prev_switches = stats.address_switch_count;
		ext_scene_prev_submits = stats.swap_count;
		ext_scene_prev_active = stats.active_cycles;
		ext_scene_prev_overwrite = stats.overwritten_count;
		return;
	}

	if (sig != ext_scene_sig && ext_scene_n < EXT_SCENE_MAX) {
		struct ext_scene_sample *s = &ext_scenes[ext_scene_n];

		s->switches = stats.address_switch_count -
			      ext_scene_prev_switches;
		s->submits = stats.swap_count - ext_scene_prev_submits;
		s->active_cycles = stats.active_cycles - ext_scene_prev_active;
		s->overwrite = stats.overwritten_count -
			       ext_scene_prev_overwrite;
		ext_scene_n++;

		ext_scene_prev_switches = stats.address_switch_count;
		ext_scene_prev_submits = stats.swap_count;
		ext_scene_prev_active = stats.active_cycles;
		ext_scene_prev_overwrite = stats.overwritten_count;
		ext_scene_sig = sig;
	}
}
#endif

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
static void print_scene_stats(void)
{
	uint32_t hz = sys_clock_hw_cycles_per_sec();

	for (uint32_t i = 0U; i < ext_scene_n && i < EXT_SCENE_MAX; i++) {
		uint32_t active = ext_scenes[i].active_cycles;
		uint32_t present = active ?
			(uint32_t)((uint64_t)ext_scenes[i].switches * hz /
				   active) : 0U;
		uint32_t submit = active ?
			(uint32_t)((uint64_t)ext_scenes[i].submits * hz /
				   active) : 0U;
		uint32_t over = active ?
			(uint32_t)((uint64_t)ext_scenes[i].overwrite * hz /
				   active) : 0U;

		printk("scene[%u] %-24s present_fps=%u submit_fps=%u "
		       "overwrite_fps=%u active_ms=%u\n",
		       i, i < 16U ? ext_scene_names[i] : "?",
		       present, submit, over,
		       active ? (uint32_t)((uint64_t)active * 1000ULL / hz) : 0U);
	}
}
#endif

#if defined(CONFIG_SHELL)
static int cmd_dtiming(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	lv_port_disp_dump_stats();
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	print_scene_stats();
#endif
	return 0;
}

SHELL_CMD_REGISTER(dtiming, NULL, "Print direct-scanout timing counters",
		   cmd_dtiming);
#endif
#endif

static void watchdog_ping_cb(lv_timer_t *timer)
{
	ARG_UNUSED(timer);

	app_watchdog_ping();
}

int main(void)
{
	const struct device *display = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

	if (!device_is_ready(display)) {
		return 0;
	}

	lvgl_lock();
	int ret = lv_port_disp_attach();

	if (ret != 0) {
		lvgl_unlock();
		printk("lvgl: display attachment failed: %d\n", ret);
		return ret;
	}
	start_demo();
	/* Ping from the UI tick: if LVGL stops running, the shared keeper stops
	 * feeding wdt0 and the SoC resets. */
	(void)lv_timer_create(watchdog_ping_cb, 1000, NULL);
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	(void)lv_timer_create(ext_scene_track_cb, 100, NULL);
#endif
	lvgl_unlock();

	return display_blanking_off(display);
}
