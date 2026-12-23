/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * LVGL display port for the suniv RGB panels.  The framebuffer geometry and
 * pixel format follow the chosen zephyr,display node.  The application owns
 * the framebuffers; this file only attaches them to the default LVGL display
 * and forwards flush/wait/sync to the suniv display driver.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
#include <zephyr/sys/clock.h>
#endif

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB)
#include <zephyr/cache.h>
#include <zephyr/drivers/display/suniv_display.h>
#endif
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB) && \
	defined(CONFIG_LV_Z_SUNIV_SWAP_STATS) && defined(CONFIG_SHELL)
#include <zephyr/shell/shell.h>
#if defined(CONFIG_DISPLAY_SUNIV_TEST_HOOKS) && defined(CONFIG_DISPLAY_SUNIV_INTERNAL_FB)
#include <zephyr/drivers/display/suniv_display_test.h>
#endif
#endif

#include <lvgl.h>

#include "lv_port_disp.h"

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB)

static const struct device *const direct_display =
	DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3)
#define EXT_FB_COUNT 3U
#else
#define EXT_FB_COUNT 2U
#endif
#define EXT_DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define EXT_FB_WIDTH DT_PROP(EXT_DISPLAY_NODE, width)
#define EXT_FB_HEIGHT DT_PROP(EXT_DISPLAY_NODE, height)
/* The display binding orders framebuffer-format as rgb565, rgb888,
 * argb8888, i.e. 2, 3 and 4 bytes per pixel.
 */
#define EXT_FB_BPP \
	(2U + (uint32_t)DT_ENUM_IDX_OR(EXT_DISPLAY_NODE, framebuffer_format, 0))
#define EXT_FB_STRIDE (EXT_FB_WIDTH * EXT_FB_BPP)
#define EXT_FB_SIZE (EXT_FB_STRIDE * EXT_FB_HEIGHT)

static uint8_t ext_fb_pool[EXT_FB_COUNT][EXT_FB_SIZE] __aligned(32);
static uint8_t *const ext_fb[EXT_FB_COUNT] = {
	ext_fb_pool[0],
	ext_fb_pool[1],
#if EXT_FB_COUNT > 2
	ext_fb_pool[2],
#endif
};
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3)
static lv_draw_buf_t ext_draw_buf3;
#endif

static bool attached;

#if defined(CONFIG_LV_Z_DOUBLE_VDB) && defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
static uint32_t sync_cycles;
static uint32_t sync_count;
#endif
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
static uint32_t refresh_count;
#endif

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
static bool captured;
static struct lv_port_disp_stats captured_stats;
static int32_t captured_bench_avg_fps = -1;
#endif

static struct {
	uint16_t x0, y0, x1, y1;
	bool valid;
} ext_dirty;

static void ext_note_area(const lv_area_t *area)
{
	if (!ext_dirty.valid) {
		ext_dirty.x0 = (uint16_t)area->x1;
		ext_dirty.y0 = (uint16_t)area->y1;
		ext_dirty.x1 = (uint16_t)area->x2 + 1U;
		ext_dirty.y1 = (uint16_t)area->y2 + 1U;
		ext_dirty.valid = true;
		return;
	}

	ext_dirty.x0 = MIN(ext_dirty.x0, (uint16_t)area->x1);
	ext_dirty.y0 = MIN(ext_dirty.y0, (uint16_t)area->y1);
	ext_dirty.x1 = MAX(ext_dirty.x1, (uint16_t)area->x2 + 1U);
	ext_dirty.y1 = MAX(ext_dirty.y1, (uint16_t)area->y2 + 1U);
}

/* LVGL rotates buffers even if its void flush callback reports no
 * progress. Keep the rendered source separate from confirmed scanout.
 */
static uint8_t *ext_rendered;
static bool ext_pending;
static bool ext_full_clean;
#if defined(CONFIG_LV_Z_DOUBLE_VDB)
static bool ext_needs_clean[EXT_FB_COUNT];
#endif
static bool ext_restart;
static lv_timer_t *ext_retry;

static void ext_recover(int err)
{
	/* A failed load can leave the old buffer scanning. Stop output
	 * before LVGL writes it. Respect an intentional user blank.
	 */
	if (err != -EAGAIN) {
		int ret = display_blanking_on(direct_display);

		ext_restart = true;
		printk("lvgl: scanout failed %d, stopped output (%d)\n", err, ret);
	}
	ext_pending = false;
	ext_full_clean = true;
	lv_timer_resume(ext_retry);
}

static void ext_wait_cb(lv_display_t *display)
{
	ARG_UNUSED(display);
	if (!ext_pending) {
		return;
	}

	int ret = suniv_display_wait_presented(direct_display);

	if (ret != 0) {
		ext_recover(ret);
		return;
	}
	ext_pending = false;
	ext_dirty.valid = false;
	lv_timer_pause(ext_retry);
}

static void ext_retry_cb(lv_timer_t *timer)
{
	struct suniv_display_stats stats;
	int ret;

	if (ext_pending) {
		ext_wait_cb(NULL);
		return;
	}
	if (ext_restart) {
		ret = display_blanking_off(direct_display);
		if (ret != 0) {
			return;
		}
		ext_restart = false;
	}
	if (suniv_display_get_stats(direct_display, &stats) != 0 || stats.blanked) {
		return;
	}
	/* Retry even on a static screen. The timer runs in the LVGL thread. */
	ret = suniv_display_present_fb(direct_display, ext_rendered, NULL);
	if (ret != 0) {
		ext_recover(ret);
		return;
	}
	ext_pending = true;
	ext_full_clean = false;
	ext_wait_cb(NULL);
}

static void ext_flush_cb(lv_display_t *display, const lv_area_t *area,
			 uint8_t *px_map)
{
	int ret;

	ext_note_area(area);
	if (!lv_display_flush_is_last(display)) {
		lv_display_flush_ready(display);
		return;
	}
	ext_rendered = px_map;
#if defined(CONFIG_LV_Z_DOUBLE_VDB)
	struct suniv_display_rect rect = {
		.x = ext_dirty.x0,
		.y = ext_dirty.y0,
		.w = ext_dirty.x1 - ext_dirty.x0,
		.h = ext_dirty.y1 - ext_dirty.y0,
	};

	for (size_t i = 0; i < EXT_FB_COUNT; i++) {
		if (px_map == ext_fb[i] && ext_needs_clean[i]) {
			ext_full_clean = true;
			ext_needs_clean[i] = false;
		}
	}
	ret = suniv_display_present_fb(direct_display, px_map, ext_full_clean ? NULL : &rect);
#else
	ret = suniv_display_present_fb(direct_display, px_map, NULL);
#endif
	if (ret != 0) {
		ext_recover(ret);
		lv_display_flush_ready(display);
		return;
	}
	ext_pending = true;
	ext_full_clean = false;
	/* Clear damage only once the wait callback has confirmed the latch. */
}

#if defined(CONFIG_LV_Z_DOUBLE_VDB)
/*
 * The driver keeps no back buffer of its own.  When LVGL reuses a framebuffer
 * that was presented earlier, copy the unchanged sync areas from the last
 * presented frame into the next render buffer and clean the destination rows
 * so the DEBE sees them when that buffer is presented.
 *
 * With three buffers LVGL also keeps the non-active third buffer coherent
 * (its internal fallback copies every sync area to off_screen and
 * off_screen2).  The third buffer is not rendered every frame, so it must
 * receive the same sync copy or it reaches scanout with stale/black content.
 */
static void ext_sync_cb(lv_display_t *display, const lv_area_t *area)
{
	uint32_t width = lv_display_get_horizontal_resolution(display);
	size_t row_bytes = (size_t)lv_area_get_width(area) * EXT_FB_BPP;
	size_t offset = ((size_t)area->y1 * width + area->x1) * EXT_FB_BPP;
	const uint8_t *src = ext_rendered;
	void *dest[2];
	uint32_t dest_count = 1U;
	void *dst;

	/* Both the active buffer and the third buffer are sync targets.
	 * Neither may still be scanned when the first row is touched.
	 */
	ext_wait_cb(display);
	if (src == NULL) {
		lv_display_sync_ready(display);
		return;
	}

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3)
	/* LVGL rotates buf1 -> buf2 -> buf3; the active buffer is the target
	 * of the next render, the last flushed one is the source. */
	lv_draw_buf_t *active = lv_display_get_buf_active(display);

	dst = active != NULL ? active->data : NULL;
	if (dst == NULL || dst == src) {
		lv_display_sync_ready(display);
		return;
	}

	/* The remaining pool buffer is the off-screen2 buffer that LVGL's
	 * built-in sync would update as well. */
	for (uint32_t i = 0U; i < EXT_FB_COUNT; i++) {
		if (ext_fb[i] != src && ext_fb[i] != dst) {
			dest[1] = ext_fb[i];
			dest_count = 2U;
			break;
		}
	}
#else
	dst = src == ext_fb[0] ? ext_fb[1] : ext_fb[0];
#endif
	dest[0] = dst;
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
	uint32_t sync_t0 = k_cycle_get_32();
#endif
	for (int32_t row = 0; row < lv_area_get_height(area); row++) {
		const uint8_t *src_row = (const uint8_t *)src + offset +
					 (size_t)row * width * EXT_FB_BPP;

		for (uint32_t d = 0U; d < dest_count; d++) {
			uint8_t *dst_row = (uint8_t *)dest[d] + offset +
					   (size_t)row * width * EXT_FB_BPP;

			memcpy(dst_row, src_row, row_bytes);
			if (IS_ENABLED(CONFIG_DCACHE) &&
			    sys_cache_data_flush_range(dst_row, row_bytes) != 0) {
				/* Each affected buffer needs a full clean on reuse. */
				for (size_t i = 0; i < EXT_FB_COUNT; i++) {
					if (dest[d] == ext_fb[i]) {
						ext_needs_clean[i] = true;
					}
				}
			}
		}
	}
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
	sync_cycles += k_cycle_get_32() - sync_t0;
	sync_count++;
#endif

	lv_display_sync_ready(display);
}
#endif

#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
static void ext_refr_ready_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	refresh_count++;
}
#endif

int lv_port_disp_attach(void)
{
	lv_display_t *disp = lv_display_get_default();
	struct display_capabilities caps;
	lv_color_format_t cf;

	if (disp == NULL) {
		return -ENODEV;
	}

	cf = lv_display_get_color_format(disp);
	display_get_capabilities(direct_display, &caps);
	if (caps.x_resolution != EXT_FB_WIDTH ||
	    caps.y_resolution != EXT_FB_HEIGHT ||
	    lv_color_format_get_size(cf) != EXT_FB_BPP) {
		printk("lvgl: extfb pool mismatch %ux%u cf_size=%u (expected %ux%u x %u B)\n",
		       caps.x_resolution, caps.y_resolution,
		       lv_color_format_get_size(cf), EXT_FB_WIDTH, EXT_FB_HEIGHT,
		       EXT_FB_BPP);
		return -EINVAL;
	}

#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3)
	if (lv_draw_buf_init(&ext_draw_buf3, EXT_FB_WIDTH, EXT_FB_HEIGHT, cf,
			     EXT_FB_STRIDE, ext_fb[2], EXT_FB_SIZE) != LV_RESULT_OK) {
		return -EINVAL;
	}
#endif

	ext_retry = lv_timer_create(ext_retry_cb, 100, NULL);
	if (ext_retry == NULL) {
		return -ENOMEM;
	}
	lv_timer_pause(ext_retry);
#if defined(CONFIG_LV_Z_DOUBLE_VDB)
	lv_display_set_buffers(disp, ext_fb[1], ext_fb[0], EXT_FB_SIZE,
			       LV_DISPLAY_RENDER_MODE_DIRECT);
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3)
	lv_display_set_3rd_draw_buffer(disp, &ext_draw_buf3);
#endif
	printk("lvgl: %u direct buffers, stride=%u\n", EXT_FB_COUNT, EXT_FB_STRIDE);
	lv_display_set_flush_wait_cb(disp, ext_wait_cb);
	lv_display_set_sync_cb(disp, ext_sync_cb);
#else
	lv_display_set_buffers(disp, ext_fb[0], NULL, EXT_FB_SIZE,
			       LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_wait_cb(disp, ext_wait_cb);
#endif
	lv_display_set_flush_cb(disp, ext_flush_cb);
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	lv_display_add_event_cb(disp, ext_refr_ready_cb,
				LV_EVENT_REFR_READY, NULL);
#endif

	attached = true;
	return 0;
}

bool lv_port_disp_ready(void)
{
	return attached;
}

bool lv_port_disp_get_stats(struct lv_port_disp_stats *stats)
{
	struct suniv_display_stats driver_stats;

	if (stats == NULL) {
		return false;
	}

	memset(stats, 0, sizeof(*stats));
	if (suniv_display_get_stats(direct_display, &driver_stats) != 0) {
		return false;
	}

	stats->frame_count = driver_stats.frame_count;
	stats->swap_count = driver_stats.swap_count;
	stats->vsync_count = driver_stats.vsync_count;
	stats->vsync_timeouts = driver_stats.vsync_timeouts;
	stats->debe_load_timeouts = driver_stats.debe_load_timeouts;
	stats->frame_drops = driver_stats.frame_drops;
	stats->dma_copy_count = driver_stats.dma_copy_count;
	stats->dma_fallback_count = driver_stats.dma_fallback_count;
#if defined(CONFIG_DISPLAY_SUNIV_TIMING_STATS)
	stats->clean_cycles = driver_stats.clean_cycles;
	stats->clean_count = driver_stats.clean_count;
	stats->vsync_wait_cycles = driver_stats.vsync_wait_cycles;
	stats->vsync_wait_count = driver_stats.vsync_wait_count;
	stats->vsync_wait_blocked_cycles =
		driver_stats.vsync_wait_blocked_cycles;
	stats->vsync_wait_blocked_count =
		driver_stats.vsync_wait_blocked_count;
	stats->submit_cycles = driver_stats.submit_cycles;
	stats->submit_count = driver_stats.submit_count;
	stats->debe_load_cycles = driver_stats.debe_load_cycles;
	stats->lap_count = driver_stats.lap_count;
#if defined(CONFIG_DISPLAY_SUNIV_SWAP_STATS)
	stats->address_switch_count = driver_stats.address_switch_count;
	stats->overwritten_count = driver_stats.overwritten_count;
	stats->first_vsync_cycle = driver_stats.first_vsync_cycle;
	stats->last_vsync_cycle = driver_stats.last_vsync_cycle;
	stats->active_cycles = driver_stats.active_cycles;
	stats->gap_count = driver_stats.gap_count;
#endif
#endif
#if defined(CONFIG_LV_Z_DOUBLE_VDB) && defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
	stats->sync_cycles = sync_cycles;
	stats->sync_count = sync_count;
#endif
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	stats->refresh_count = refresh_count;
#endif
	return true;
}

void lv_port_disp_capture_stats(int32_t bench_avg_fps)
{
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
	if (lv_port_disp_get_stats(&captured_stats)) {
		captured_bench_avg_fps = bench_avg_fps;
		captured = true;
	}
#else
	ARG_UNUSED(bench_avg_fps);
#endif
}

void lv_port_disp_dump_stats(void)
{
#if defined(CONFIG_LV_Z_SUNIV_DIRECT_TIMING)
	struct lv_port_disp_stats stats;
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	int32_t bench_avg_fps = -1;
#endif
	uint32_t hz = sys_clock_hw_cycles_per_sec();
	uint32_t clean_us;
	uint32_t submit_us;
	uint32_t wait_us;
	uint32_t blocked_us;
	uint32_t sync_us;
	bool have_stats;

	if (captured) {
		stats = captured_stats;
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
		bench_avg_fps = captured_bench_avg_fps;
#endif
		have_stats = true;
	} else {
		have_stats = lv_port_disp_get_stats(&stats);
	}
	if (!have_stats) {
		return;
	}

	clean_us = (uint32_t)((uint64_t)stats.clean_cycles * 1000000ULL / hz);
	submit_us = (uint32_t)((uint64_t)stats.submit_cycles * 1000000ULL / hz);
	wait_us = (uint32_t)((uint64_t)stats.vsync_wait_cycles * 1000000ULL /
			     hz);
	blocked_us = (uint32_t)((uint64_t)stats.vsync_wait_blocked_cycles *
				1000000ULL / hz);
	sync_us = (uint32_t)((uint64_t)stats.sync_cycles * 1000000ULL / hz);

	printk("dtiming frames=%u clean_us=%u clean_n=%u clean_avg=%u "
	       "submit_us=%u submit_n=%u submit_avg=%u "
	       "wait_us=%u wait_n=%u wait_avg=%u wait_blocked_us=%u wait_blocked_n=%u "
	       "sync_us=%u sync_n=%u sync_avg=%u "
	       "lap=%u drops=%u timeouts=%u\n",
	       stats.frame_count,
	       clean_us, stats.clean_count,
	       stats.clean_count ? clean_us / stats.clean_count : 0U,
	       submit_us, stats.submit_count,
	       stats.submit_count ? submit_us / stats.submit_count : 0U,
	       wait_us, stats.vsync_wait_count,
	       stats.vsync_wait_count ? wait_us / stats.vsync_wait_count : 0U,
	       blocked_us, stats.vsync_wait_blocked_count,
	       sync_us, stats.sync_count,
	       stats.sync_count ? sync_us / stats.sync_count : 0U,
	       stats.lap_count, stats.frame_drops,
	       stats.debe_load_timeouts);
#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS)
	{
		uint32_t active_ms = stats.active_cycles ?
			(uint32_t)((uint64_t)stats.active_cycles * 1000ULL /
				   hz) : 0U;
		uint32_t submit_fps = stats.active_cycles ?
			(uint32_t)((uint64_t)stats.swap_count * hz /
				   stats.active_cycles) : 0U;
		uint32_t render_fps = bench_avg_fps >= 0 ?
			(uint32_t)bench_avg_fps : submit_fps;
		uint32_t refresh_fps = stats.active_cycles ?
			(uint32_t)((uint64_t)stats.refresh_count * hz /
				   stats.active_cycles) : 0U;
		uint32_t present_fps = stats.active_cycles ?
			(uint32_t)((uint64_t)stats.address_switch_count * hz /
				   stats.active_cycles) : 0U;
		uint32_t overwrite =
			stats.swap_count > stats.address_switch_count ?
				stats.swap_count - stats.address_switch_count :
				0U;
		uint32_t overwrite_permille = stats.swap_count ?
			(uint32_t)((uint64_t)overwrite * 1000ULL /
				   stats.swap_count) : 0U;
		uint32_t overwrite_fps = stats.active_cycles ?
			(uint32_t)((uint64_t)overwrite * hz /
				   stats.active_cycles) : 0U;
		uint32_t permille = stats.vsync_count ?
			(uint32_t)((uint64_t)stats.swap_count * 1000ULL /
				   stats.vsync_count) : 0U;
		uint32_t vsync_hz = (stats.last_vsync_cycle -
				      stats.first_vsync_cycle) ?
			(uint32_t)((uint64_t)(stats.vsync_count - 1U) * hz /
				   (stats.last_vsync_cycle -
				    stats.first_vsync_cycle)) : 0U;
		uint32_t blocked_permille = stats.vsync_wait_count ?
			(uint32_t)((uint64_t)stats.vsync_wait_blocked_count *
				   1000ULL / stats.vsync_wait_count) : 0U;

		printk("swapstats active_ms=%u gaps=%u render_fps=%u "
		       "refresh_fps=%u submit_fps=%u present_fps=%u "
		       "overwrite=%u overwrite_pct=%u.%u overwrite_fps=%u "
		       "swap=%u vsync=%u ratio=%u.%03u vsync_hz=%u "
		       "wait_blocked_pct=%u.%u\n",
		       active_ms, stats.gap_count, render_fps, refresh_fps,
		       submit_fps, present_fps, overwrite,
		       overwrite_permille / 10U, overwrite_permille % 10U,
		       overwrite_fps, stats.swap_count, stats.vsync_count,
		       permille / 1000U, permille % 1000U, vsync_hz,
		       blocked_permille / 10U, blocked_permille % 10U);
	}
#endif
#else
	/* No statistics in this build. */
#endif
}

#if defined(CONFIG_LV_Z_SUNIV_SWAP_STATS) && defined(CONFIG_SHELL)
struct lv_port_disp_test_result {
	const void *before;
	const void *after;
	const void *scan;
	uint16_t px0;
	uint16_t pxmid;
	uint32_t load_timeouts;
	uint32_t drops;
	bool blanked;
};

static int lv_port_disp_blank_test(bool on,
				   struct lv_port_disp_test_result *result)
{
	const uint8_t *px;
	int ret;

	if (result == NULL) {
		return -EINVAL;
	}

	memset(result, 0, sizeof(*result));
	result->before = suniv_display_last_presented(direct_display);
	ret = on ? display_blanking_on(direct_display) :
		   display_blanking_off(direct_display);
	result->after = suniv_display_last_presented(direct_display);
	result->scan = suniv_display_get_scan_buffer(direct_display);
	px = result->after;
	if (px != NULL) {
		size_t mid = ((size_t)(EXT_FB_HEIGHT / 2U) * EXT_FB_WIDTH +
			      EXT_FB_WIDTH / 2U) * EXT_FB_BPP;

		/* Report the first two bytes of each pixel. */
		result->px0 = (uint16_t)(px[0] | (px[1] << 8));
		result->pxmid = (uint16_t)(px[mid] | (px[mid + 1U] << 8));
	}
	return ret;
}

static int cmd_blanktest(const struct shell *sh, size_t argc, char **argv)
{
	struct lv_port_disp_test_result result;
	bool on;
	int ret;

	ARG_UNUSED(argc);
	if (strcmp(argv[1], "on") == 0) {
		on = true;
	} else if (strcmp(argv[1], "off") == 0) {
		on = false;
	} else {
		shell_error(sh, "usage: blanktest on|off");
		return -EINVAL;
	}

	ret = lv_port_disp_blank_test(on, &result);
	shell_print(sh, "blanktest %s ret=%d last_before=%p last_after=%p "
		    "scan=%p px0=0x%04x pxmid=0x%04x",
		    argv[1], ret, result.before, result.after, result.scan,
		    result.px0, result.pxmid);
	return ret;
}

SHELL_CMD_ARG_REGISTER(blanktest, NULL, "blanktest on|off", cmd_blanktest, 2, 0);

/* Without an internal framebuffer display_clear() cannot consume the
 * injected fault, leaving it armed for an unrelated display operation.
 */
#if defined(CONFIG_DISPLAY_SUNIV_TEST_HOOKS) && defined(CONFIG_DISPLAY_SUNIV_INTERNAL_FB)
static int lv_port_disp_clear_test(bool prime_fb1,
				   struct lv_port_disp_test_result *result)
{
	struct suniv_display_stats stats = {0};
	int ret;

	if (result == NULL) {
		return -EINVAL;
	}

	memset(result, 0, sizeof(*result));
	result->before = suniv_display_last_presented(direct_display);
	if (prime_fb1) {
		/* Make the app's fb1 the last presented frame, so recovery
		 * must restore it rather than the internal fb0 fallback. */
		ret = suniv_display_present_fb(direct_display, ext_fb[1], NULL);
		if (ret != 0) {
			goto report;
		}
		ret = suniv_display_wait_presented(direct_display);
		if (ret != 0) {
			goto report;
		}
	}
	ret = suniv_display_get_stats(direct_display, &stats);
	if (ret != 0 || stats.blanked) {
		ret = ret != 0 ? ret : -EAGAIN;
		goto report;
	}
	result->before = suniv_display_last_presented(direct_display);
	suniv_display_debug_fail_next_load(direct_display);
	ret = display_clear(direct_display);

report:
	(void)suniv_display_get_stats(direct_display, &stats);
	result->after = suniv_display_last_presented(direct_display);
	result->scan = suniv_display_get_scan_buffer(direct_display);
	result->load_timeouts = stats.debe_load_timeouts;
	result->drops = stats.frame_drops;
	result->blanked = stats.blanked;
	return ret;
}

static int cmd_cleartest(const struct shell *sh, size_t argc, char **argv)
{
	bool prime_fb1 = argc > 1 && strcmp(argv[1], "fb1") == 0;
	struct lv_port_disp_test_result result;
	int ret;

	ret = lv_port_disp_clear_test(prime_fb1, &result);
	shell_print(sh, "cleartest ret=%d last_before=%p last_after=%p "
		    "scan=%p load_timeouts=%u drops=%u blanked=%d",
		    ret, result.before, result.after, result.scan,
		    result.load_timeouts, result.drops, result.blanked);
	return ret;
}

SHELL_CMD_REGISTER(cleartest, NULL, "Clear and exercise load recovery",
		   cmd_cleartest);
#endif /* CONFIG_DISPLAY_SUNIV_TEST_HOOKS && CONFIG_DISPLAY_SUNIV_INTERNAL_FB */
#endif /* CONFIG_LV_Z_SUNIV_SWAP_STATS && CONFIG_SHELL */

#else /* CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB */

int lv_port_disp_attach(void)
{
	return 0;
}

bool lv_port_disp_ready(void)
{
	return false;
}

bool lv_port_disp_get_stats(struct lv_port_disp_stats *stats)
{
	ARG_UNUSED(stats);

	return false;
}

void lv_port_disp_capture_stats(int32_t bench_avg_fps)
{
	ARG_UNUSED(bench_avg_fps);
}

void lv_port_disp_dump_stats(void)
{
}

#endif /* CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB */
