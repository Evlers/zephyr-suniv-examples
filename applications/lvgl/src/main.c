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

#include <lvgl.h>
#include <lv_demos.h>
#include <lvgl_zephyr.h>

#include "app_watchdog.h"
#include "lv_port_disp.h"

static void start_demo(void)
{
#if defined(CONFIG_LV_Z_DEMO_WIDGETS)
	lv_demo_widgets();
#elif defined(CONFIG_LV_Z_DEMO_BENCHMARK)
	lv_demo_benchmark();
#elif defined(CONFIG_LV_Z_DEMO_MUSIC)
	lv_demo_music();
#elif defined(CONFIG_LV_Z_DEMO_KEYPAD_AND_ENCODER)
	lv_demo_keypad_encoder();
#else
#error "Select one LVGL demo with the LV_Z_DEMO Kconfig choice"
#endif
}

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
	(void)lv_port_disp_attach();
	start_demo();
	/* Ping from the UI tick: if LVGL stops running, the shared keeper stops
	 * feeding wdt0 and the SoC resets. */
	(void)lv_timer_create(watchdog_ping_cb, 1000, NULL);
	lvgl_unlock();

	(void)display_blanking_off(display);
	return 0;
}
