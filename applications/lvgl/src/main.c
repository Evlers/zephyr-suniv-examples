/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * LVGL official demo on the Evlers Reel RGB panel and GT911 touch.  The demo
 * is selected at build time with the LV_Z_DEMO Kconfig choice.  CPU/FPS
 * monitoring and the LVGL shell are enabled by the application config.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <lvgl.h>
#include <lv_demos.h>
#include <lvgl_zephyr.h>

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

int main(void)
{
	const struct device *display = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

	if (!device_is_ready(display)) {
		return 0;
	}

	lvgl_lock();
	start_demo();
	lvgl_unlock();

	(void)display_blanking_off(display);

	while (true) {
		uint32_t sleep_ms;

		lvgl_lock();
		sleep_ms = lv_timer_handler();
		lvgl_unlock();

		k_msleep(MIN(sleep_ms, INT32_MAX));
	}

	return 0;
}
