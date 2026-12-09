/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * SPI NOR example application entry point.
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

int main(void)
{
	printk("Hello from Zephyr (%s)\n", CONFIG_BOARD_TARGET);

	while (1) {
		k_msleep(1000);
	}
}
