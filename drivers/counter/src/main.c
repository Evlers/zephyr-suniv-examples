/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Counter example application entry point.
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "app_watchdog.h"

int main(void)
{
	printk("Hello from Zephyr (%s)\n", CONFIG_BOARD_TARGET);

	app_watchdog_run();

	return 0;
}
