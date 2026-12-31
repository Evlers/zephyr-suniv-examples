/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * CIR infrared receiver test application.
 *
 * Prints decoded NEC scancodes and key events from the input subsystem and
 * exposes the driver statistics through the shell.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/input/suniv_cir.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>

#define CIR_NODE DT_NODELABEL(cir)

static const struct device *const cir_dev = DEVICE_DT_GET_OR_NULL(CIR_NODE);

static void cir_input_cb(struct input_event *evt, void *user_data)
{
	ARG_UNUSED(user_data);

	if (cir_dev == NULL || evt->dev != cir_dev) {
		return;
	}

	if (evt->type == INPUT_EV_MSC && evt->code == INPUT_MSC_SCAN) {
		printk("cir: scancode 0x%08x\n", (uint32_t)evt->value);
	} else if (evt->type == INPUT_EV_KEY && evt->sync) {
		printk("cir: key %u %s\n", evt->code, evt->value != 0 ? "down" : "up");
	}
}

INPUT_CALLBACK_DEFINE(NULL, cir_input_cb, NULL);

static void cir_print_stats(const struct shell *sh)
{
	struct suniv_cir_stats stats;
	int ret;

	ret = suniv_cir_get_stats(cir_dev, &stats);
	if (ret == -ENOTSUP) {
		shell_print(sh, "statistics disabled (CONFIG_CIR_SUNIV_STATS=n)");
		return;
	}
	if (ret != 0) {
		shell_error(sh, "statistics read failed (%d)", ret);
		return;
	}

	shell_print(sh,
		    "bytes=%u packets=%u frames=%u repeats=%u errors=%u overflows=%u drops=%u last=0x%08x",
		    stats.raw_bytes, stats.packets, stats.frames, stats.repeats,
		    stats.errors, stats.overflows, stats.drops, stats.last_scancode);
}

static int cmd_cir_info(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (cir_dev == NULL) {
		shell_error(sh, "CIR node is disabled (apply boards/mangopi_r3_f1c200s.overlay)");
		return -ENODEV;
	}

	shell_print(sh, "%s: %s", cir_dev->name,
		    device_is_ready(cir_dev) ? "ready" : "not ready");
	cir_print_stats(sh);

	return 0;
}

static int cmd_cir_stats(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (cir_dev == NULL) {
		shell_error(sh, "CIR node is disabled (apply boards/mangopi_r3_f1c200s.overlay)");
		return -ENODEV;
	}

	cir_print_stats(sh);

	return 0;
}

SHELL_CMD_REGISTER(cir_info, NULL, "Show CIR device state and statistics", cmd_cir_info);
SHELL_CMD_REGISTER(cir_stats, NULL, "Show CIR receiver statistics", cmd_cir_stats);

int main(void)
{
	printk("CIR example on %s\n", CONFIG_BOARD_TARGET);

	if (cir_dev == NULL) {
		printk("CIR node is disabled; apply boards/mangopi_r3_f1c200s.overlay\n");
		return 0;
	}

	if (!device_is_ready(cir_dev)) {
		printk("CIR device %s is not ready\n", cir_dev->name);
		return 0;
	}

	printk("CIR device %s ready; point a NEC remote at the receiver\n",
	       cir_dev->name);

	return 0;
}
