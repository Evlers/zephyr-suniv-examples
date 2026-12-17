/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The shell starts each hardware watchdog test explicitly.
 */

#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>

static const struct device *const wdt = DEVICE_DT_GET(DT_NODELABEL(wdt0));
static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(started, 0, 1);
static uint32_t feed_count;
static uint32_t requested_ms;
static bool feeding;

/* Hold lock across reconfiguration so a feed cannot race a stopped timer. */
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
		k_sem_give(&started);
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
	ret = device_is_ready(wdt) ? start_locked((uint32_t)ms) : -ENODEV;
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
	ret = device_is_ready(wdt) ? wdt_disable(wdt) : -ENODEV;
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

int main(void)
{
	k_timeout_t delay = K_FOREVER;

	printk("Suniv watchdog test: wdt_test info|start <ms>|stop|disable|status\n");

	/* Sleep until the first explicit start. A restart wakes the thread
	 * immediately even if the previous interval was longer.
	 */
	for (;;) {
		(void)k_sem_take(&started, delay);
		k_mutex_lock(&lock, K_FOREVER);
		if (feeding) {
			int ret = wdt_feed(wdt, 0);

			if (ret == 0) {
				feed_count++;
			} else {
				feeding = false;
			}
		}
		delay = feeding ? K_MSEC(200) : K_FOREVER;
		k_mutex_unlock(&lock);
	}
}
