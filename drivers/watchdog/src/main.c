/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Direct watchdog test. The main thread feeds only after shell progress.
 * An explicit start replaces the automatic 10 s guard with a test interval.
 */

#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/drivers/misc/suniv_boot_mailbox.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>

#include "shell_watchdog.h"

#define DEFAULT_TIMEOUT_MS 10000U

static const struct device *const wdt = DEVICE_DT_GET(DT_NODELABEL(wdt0));
static K_MUTEX_DEFINE(lock);
static uint32_t feed_count;
static uint32_t requested_ms;
static bool feeding;

static int start_locked(uint32_t ms)
{
	const struct wdt_timeout_cfg cfg = {
		.window = { .min = 0U, .max = ms },
		.flags = WDT_FLAG_RESET_SOC,
	};
	int ret;

	if (requested_ms != 0U) {
		ret = wdt_disable(wdt);
		if (ret < 0) {
			return ret;
		}
		feeding = false;
		requested_ms = 0U;
	}

	ret = wdt_install_timeout(wdt, &cfg);
	if (ret == 0) {
		ret = wdt_setup(wdt, 0U);
	}
	if (ret == 0) {
		requested_ms = ms;
		feed_count = 0U;
		feeding = true;
	}
	return ret;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t ms;
	uint32_t count;
	bool active;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	k_mutex_lock(&lock, K_FOREVER);
	ms = requested_ms;
	count = feed_count;
	active = feeding;
	k_mutex_unlock(&lock);
	shell_print(sh, "state=%s requested=%u ms feeds=%u",
		    active ? "feeding" : (ms ? "expiring" : "disabled"), ms, count);
	return 0;
}

static int cmd_info(const struct shell *sh, size_t argc, char **argv)
{
	if (!device_is_ready(wdt)) {
		shell_error(sh, "watchdog device is not ready");
		return -ENODEV;
	}

	shell_print(sh, "device: %s", wdt->name);
	shell_print(sh, "intervals: 1000 2000 3000 4000 5000 6000 "
			"8000 10000 12000 14000 16000 ms");
	shell_print(sh, "response: SoC reset; no window, callback or pause");
	return cmd_status(sh, argc, argv);
}

static int cmd_start(const struct shell *sh, size_t argc, char **argv)
{
	char *end;
	unsigned long ms = strtoul(argv[1], &end, 0);
	int ret;

	if (end == argv[1] || *end != '\0' || ms == 0UL || ms > 16000UL) {
		shell_error(sh, "usage: wdt_test start <1..16000>");
		return -EINVAL;
	}

	k_mutex_lock(&lock, K_FOREVER);
	ret = start_locked((uint32_t)ms);
	k_mutex_unlock(&lock);
	if (ret < 0) {
		shell_error(sh, "watchdog start failed: %d", ret);
		return ret;
	}
	return cmd_status(sh, argc, argv);
}

static int cmd_stop(const struct shell *sh, size_t argc, char **argv)
{
	bool active;

	k_mutex_lock(&lock, K_FOREVER);
	active = feeding;
	feeding = false;
	k_mutex_unlock(&lock);
	return active ? cmd_status(sh, argc, argv) : -EINVAL;
}

static int cmd_disable(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	k_mutex_lock(&lock, K_FOREVER);
	ret = wdt_disable(wdt);
	if (ret == 0) {
		feeding = false;
		requested_ms = 0U;
	}
	k_mutex_unlock(&lock);
	return ret < 0 ? ret : cmd_status(sh, argc, argv);
}

SHELL_STATIC_SUBCMD_SET_CREATE(wdt_test_cmds,
	SHELL_CMD(info, NULL, "Show watchdog capabilities and state",
		  cmd_info),
	SHELL_CMD_ARG(start, NULL, "Start and feed: wdt_test start <ms>",
		      cmd_start, 2, 0),
	SHELL_CMD(stop, NULL, "Stop feeding; leave the watchdog armed",
		  cmd_stop),
	SHELL_CMD(disable, NULL, "Stop feeding and disable the watchdog",
		  cmd_disable),
	SHELL_CMD(status, NULL, "Show feed count and state", cmd_status),
);

SHELL_CMD_REGISTER(wdt_test, &wdt_test_cmds, "Suniv watchdog test", NULL);

static int start_guard(void)
{
	int ret;

	if (!device_is_ready(wdt)) {
		return -ENODEV;
	}

	k_mutex_lock(&lock, K_FOREVER);
	ret = start_locked(DEFAULT_TIMEOUT_MS);
	k_mutex_unlock(&lock);
	if (ret < 0) {
		printk("watchdog setup failed: %d\n", ret);
	}
	return ret;
}

SYS_INIT(start_guard, APPLICATION, 0);

int main(void)
{
	bool confirmed = false;

	printk("Suniv watchdog test: wdt_test info|start <ms>|stop|disable|status\n");

	/* Every supported hardware interval is at least one second. A fixed
	 * cadence also accommodates shortening the interval from the shell.
	 */
	for (;;) {
		bool ready = shell_watchdog_ready();

		k_mutex_lock(&lock, K_FOREVER);
		if (feeding && ready) {
			int ret = wdt_feed(wdt, 0);

			if (ret == 0) {
				feed_count++;
				if (!confirmed && suniv_boot_confirm_boot() == 0) {
					confirmed = true;
				}
			} else {
				feeding = false;
			}
		}
		k_mutex_unlock(&lock);
		k_msleep(200);
	}
}
