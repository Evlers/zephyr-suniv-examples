/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * LVGL display port for the Evlers Reel suniv panel.  This header is
 * driver-agnostic on purpose: only lv_port_disp.c includes suniv_display.h.
 */

#ifndef LV_PORT_DISP_H_
#define LV_PORT_DISP_H_

#include <stdbool.h>
#include <stdint.h>

/* Driver-independent snapshot of the display counters used by dtiming and
 * the per-scene tracker in main.c.  Fields that the current build does not
 * collect are zero.
 */
struct lv_port_disp_stats {
	uint32_t frame_count;
	uint32_t swap_count;
	uint32_t vsync_count;
	uint32_t vsync_timeouts;
	uint32_t debe_load_timeouts;
	uint32_t frame_drops;
	uint32_t dma_copy_count;
	uint32_t dma_fallback_count;
	uint32_t clean_cycles;
	uint32_t clean_count;
	uint32_t vsync_wait_cycles;
	uint32_t vsync_wait_count;
	uint32_t vsync_wait_blocked_cycles;
	uint32_t vsync_wait_blocked_count;
	uint32_t submit_cycles;
	uint32_t submit_count;
	uint32_t debe_load_cycles;
	uint32_t lap_count;
	uint32_t address_switch_count;
	uint32_t overwritten_count;
	uint32_t first_vsync_cycle;
	uint32_t last_vsync_cycle;
	uint32_t active_cycles;
	uint32_t gap_count;
	uint32_t sync_cycles;
	uint32_t sync_count;
	uint32_t refresh_count;
};

/* Take the default LVGL display, set the application framebuffers and hook
 * the flush/wait/sync callbacks.  Call with the LVGL lock held. */
int lv_port_disp_attach(void);

/* True after a successful attach. */
bool lv_port_disp_ready(void);

/* Copy the current display counters.  False if the driver is unavailable. */
bool lv_port_disp_get_stats(struct lv_port_disp_stats *stats);

/* Latch a snapshot for a later lv_port_disp_dump_stats().  Called from the
 * benchmark end hook; bench_avg_fps is -1 until the benchmark ends. */
void lv_port_disp_capture_stats(int32_t bench_avg_fps);

/* Print dtiming/swapstats from the latched snapshot or the live counters.
 * Empty when DIRECT_TIMING is disabled. */
void lv_port_disp_dump_stats(void);

#endif /* LV_PORT_DISP_H_ */
