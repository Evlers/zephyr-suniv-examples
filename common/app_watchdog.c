/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared watchdog keeper for the suniv examples.
 *
 * The keeper arms wdt0 with a 10 s timeout and feeds it from a system
 * workqueue, but only while the application reports activity through
 * app_watchdog_ping(). A hung application stops pinging, the keeper stops
 * feeding and the SoC resets. Feeding unconditionally from a separate thread
 * would keep a dead application alive indefinitely.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/misc/suniv_boot_mailbox.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include "app_watchdog.h"

LOG_MODULE_REGISTER(app_watchdog, LOG_LEVEL_INF);

#define WDT_TIMEOUT_MS  10000U
#define FEED_PERIOD_MS  1000U
#define PING_WINDOW_MS  3000U

BUILD_ASSERT(!IS_ENABLED(CONFIG_WDT_DISABLE_AT_BOOT),
	     "the bootloader-armed watchdog must stay enabled");

static const struct device *wdt;
static struct k_work_delayable feed_work;
static atomic_t last_ping_ms;
static bool boot_confirmed;

void app_watchdog_ping(void)
{
	atomic_set(&last_ping_ms, (atomic_val_t)k_uptime_get_32());
}

void app_watchdog_run(void)
{
	for (;;) {
		app_watchdog_ping();
		k_sleep(K_SECONDS(1));
	}
}

static void feed_work_handler(struct k_work *work)
{
	int32_t now = (int32_t)k_uptime_get_32();
	int32_t last = (int32_t)atomic_get(&last_ping_ms);

	ARG_UNUSED(work);

	if ((now - last) <= (int32_t)PING_WINDOW_MS) {
		(void)wdt_feed(wdt, 0);
		/* The application reached a monitored context and the keeper
		 * fed it: this boot is confirmed. Retry until the bootloader
		 * mailbox is present (an older bootloader has no magic). */
		if (!boot_confirmed &&
		    suniv_boot_confirm_boot() == 0) {
			boot_confirmed = true;
		}
	} else {
		LOG_WRN_ONCE("no application ping; stop feeding the watchdog");
	}

	(void)k_work_reschedule(&feed_work, K_MSEC(FEED_PERIOD_MS));
}

static int app_watchdog_start(void)
{
	static const struct wdt_timeout_cfg timeout = {
		.window = { .min = 0U, .max = WDT_TIMEOUT_MS },
		.callback = NULL,
		.flags = WDT_FLAG_RESET_SOC,
	};
	int ret;

	wdt = DEVICE_DT_GET(DT_NODELABEL(wdt0));
	if (!device_is_ready(wdt)) {
		LOG_ERR("wdt0 not ready");
		return -ENODEV;
	}

	ret = wdt_install_timeout(wdt, &timeout);
	if (ret != 0) {
		LOG_ERR("wdt install failed (%d)", ret);
		return ret;
	}

	ret = wdt_setup(wdt, 0U);
	if (ret != 0) {
		LOG_ERR("wdt setup failed (%d)", ret);
		return ret;
	}

	/* Allow the application some time for its first ping after init. */
	app_watchdog_ping();
	k_work_init_delayable(&feed_work, feed_work_handler);
	(void)k_work_reschedule(&feed_work, K_MSEC(FEED_PERIOD_MS));
	return 0;
}

SYS_INIT(app_watchdog_start, APPLICATION, 0);
