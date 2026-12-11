/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics application entry point.
 *
 * The shell and optional LVGL interface share the diagnostics backend.
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "app_watchdog.h"
#include "reel_backend.h"

#if defined(CONFIG_REEL_DIAGNOSTICS_UI)
int reel_ui_run(void);
#endif

int main(void)
{
	printk("Evlers Reel diagnostics\n");
	printk("Commands: reel status | reel selftest | reel display|touch|audio|"
	       "storage|usb|video|esp32|bus|pmic ...\n");

	reel_backend_init();
	(void)reel_usb_init();

#if defined(CONFIG_REEL_DIAGNOSTICS_UI)
	int ret = reel_ui_run();

	if (ret != 0) {
		printk("reel: touch UI unavailable (%d); shell ready\n", ret);
	} else {
		/* The LVGL UI tick pings the shared watchdog keeper. */
		return 0;
	}
#endif

	/* Without a UI tick, the main thread is the monitored context. */
	app_watchdog_run();

	return 0;
}
