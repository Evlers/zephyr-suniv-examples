/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Suniv watchdog shell test. The watchdog is never armed automatically: the
 * user must run "wdt_test start <ms>". A k_timer feeds it until "wdt_test
 * stop" (leave it armed and let it reset) or "wdt_test disable".
 */

#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

static const struct device *const wdt = DEVICE_DT_GET(DT_NODELABEL(wdt0));

static struct k_timer feed_timer;
static atomic_t feed_count;
static atomic_t armed;
static uint32_t requested_ms;

static void feed_timer_cb(struct k_timer *timer)
{
	int ret;

	ARG_UNUSED(timer);

	ret = wdt_feed(wdt, 0);
	if (ret == 0) {
		atomic_inc(&feed_count);
	} else {
		printk("watchdog feed failed: %d\n", ret);
	}
}

static int cmd_info(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!device_is_ready(wdt)) {
		shell_error(sh, "watchdog device is not ready");
		return -ENODEV;
	}

	shell_print(sh, "device: %s", wdt->name);
	shell_print(sh, "intervals: 1000 2000 3000 4000 5000 6000 "
			"8000 10000 12000 14000 16000 ms");
	shell_print(sh, "response: SoC reset; no window, callback or pause");
	shell_print(sh, "state: %s", atomic_get(&armed) ? "armed" : "idle");

	return 0;
}

static int cmd_start(const struct shell *sh, size_t argc, char **argv)
{
	struct wdt_timeout_cfg cfg = {
		.window = { .min = 0U, .max = 0U },
		.callback = NULL,
		.flags = WDT_FLAG_RESET_SOC,
	};
	char *end = NULL;
	unsigned long ms;
	uint32_t period;
	int ret;

	if (argc != 2U) {
		shell_error(sh, "usage: wdt_test start <timeout_ms>");
		return -EINVAL;
	}
	if (atomic_get(&armed)) {
		shell_error(sh, "watchdog is already armed");
		return -EBUSY;
	}

	ms = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || ms == 0UL) {
		shell_error(sh, "invalid timeout: %s", argv[1]);
		return -EINVAL;
	}
	cfg.window.max = (uint32_t)ms;

	ret = wdt_install_timeout(wdt, &cfg);
	if (ret < 0) {
		shell_error(sh, "install_timeout(%lu) failed: %d", ms, ret);
		return ret;
	}

	ret = wdt_setup(wdt, 0U);
	if (ret < 0) {
		shell_error(sh, "setup failed: %d", ret);
		return ret;
	}

	requested_ms = (uint32_t)ms;
	period = MAX(requested_ms / 3U, 10U);
	atomic_set(&feed_count, 0);
	atomic_set(&armed, 1);
	k_timer_start(&feed_timer, K_MSEC(period), K_MSEC(period));

	shell_print(sh, "armed: requested=%u ms, feed period=%u ms",
		    requested_ms, period);

	return 0;
}

static int cmd_stop(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!atomic_get(&armed)) {
		shell_error(sh, "watchdog is not armed");
		return -EINVAL;
	}

	k_timer_stop(&feed_timer);
	atomic_set(&armed, 0);
	shell_print(sh, "feeding stopped; watchdog remains enabled and should "
			"reset the SoC");

	return 0;
}

static int cmd_disable(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	k_timer_stop(&feed_timer);
	atomic_set(&armed, 0);
	ret = wdt_disable(wdt);
	if (ret < 0) {
		shell_error(sh, "wdt_disable failed: %d", ret);
		return ret;
	}

	shell_print(sh, "watchdog disabled");
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "state=%s requested=%u ms feeds=%d",
		    atomic_get(&armed) ? "armed" : "idle", requested_ms,
		    (int)atomic_get(&feed_count));

	return 0;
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

SHELL_CMD_REGISTER(wdt_test, &wdt_test_cmds,
		   "Suniv watchdog test (does not arm automatically)", NULL);

int main(void)
{
	int ret;

	printk("Suniv watchdog test; watchdog is NOT armed at boot\n");
	printk("Commands: wdt_test info|start <ms>|stop|disable|status\n");

	if (!device_is_ready(wdt)) {
		printk("watchdog device is not ready\n");
		return 0;
	}

	k_timer_init(&feed_timer, feed_timer_cb, NULL);

	/*
	 * A watchdog reset can leave the block enabled. Clear it before the
	 * shell is usable so the sample cannot enter a reset loop.
	 */
	ret = wdt_disable(wdt);
	printk("boot wdt_disable: %d%s\n", ret,
	       ret == -EFAULT ? " (was not enabled)" : "");

	return 0;
}
