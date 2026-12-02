/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Address-targeted NS2009 tests on the MangoPi R3 TWI0 bus.
 *
 * NS2009 protocol:
 *   write one command byte (0xc0 X, 0xd0 Y, 0xe0 Z1)
 *   repeated START, read two bytes
 *   value = (byte0 << 4) | (byte1 >> 4); byte1[3:0] must be zero.
 *
 * The commands select an ADC input and are low-power/auto-power-down; they do
 * not write configuration or touch state. There is no device-ID register.
 */

#include <errno.h>
#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "i2c_test.h"

#define NS2009_NACK_ADDR  0x7fU
#define NS2009_DEFAULT_N  5U
#define NS2009_MAX_N      20U

static const struct device *const i2c0 = DEVICE_DT_GET(DT_NODELABEL(i2c0));

struct axis_stats {
	const char *name;
	uint8_t command;
	uint16_t minimum;
	uint16_t maximum;
	uint16_t last;
	bool valid;
};

int ns2009_read(uint8_t command, uint16_t *value)
{
	uint8_t data[2];
	int ret;

	ret = i2c_write_read(i2c0, NS2009_ADDR, &command, 1, data,
			      sizeof(data));
	if (ret != 0) {
		return ret;
	}
	if ((data[1] & 0x0fU) != 0U) {
		return -EIO;
	}

	*value = ((uint16_t)data[0] << 4) | (data[1] >> 4);
	return 0;
}

static void stats_update(struct axis_stats *stats, uint16_t value)
{
	if (!stats->valid) {
		stats->minimum = value;
		stats->maximum = value;
		stats->valid = true;
	} else {
		stats->minimum = MIN(stats->minimum, value);
		stats->maximum = MAX(stats->maximum, value);
	}
	stats->last = value;
}

static int cmd_ns2009(const struct shell *sh, size_t argc, char **argv)
{
	struct axis_stats axes[] = {
		{ .name = "X", .command = NS2009_CMD_X },
		{ .name = "Y", .command = NS2009_CMD_Y },
		{ .name = "Z1", .command = NS2009_CMD_Z1 },
	};
	uint32_t count = NS2009_DEFAULT_N;

	if (argc > 1) {
		count = (uint32_t)strtoul(argv[1], NULL, 0);
	}
	if (count == 0U || count > NS2009_MAX_N) {
		shell_error(sh, "count must be 1..%u", NS2009_MAX_N);
		return -EINVAL;
	}
	if (!device_is_ready(i2c0)) {
		shell_error(sh, "i2c0 is not ready");
		return -ENODEV;
	}

	shell_print(sh, "NS2009 at 0x%02x on %s, %u reads",
		    NS2009_ADDR, i2c0->name, count);

	for (uint32_t iteration = 1U; iteration <= count; iteration++) {
		uint16_t values[ARRAY_SIZE(axes)];

		for (size_t axis = 0U; axis < ARRAY_SIZE(axes); axis++) {
			int ret = ns2009_read(axes[axis].command,
					      &values[axis]);

			if (ret != 0) {
				shell_error(sh, "read %s failed: %d",
					    axes[axis].name, ret);
				return ret;
			}
			stats_update(&axes[axis], values[axis]);
		}

		shell_print(sh, "%2u: X=%4u Y=%4u Z1=%4u",
			    iteration, values[0], values[1], values[2]);
	}

	for (size_t axis = 0U; axis < ARRAY_SIZE(axes); axis++) {
		shell_print(sh, "%s: min=%u max=%u span=%u last=%u",
			    axes[axis].name, axes[axis].minimum,
			    axes[axis].maximum,
			    (uint32_t)axes[axis].maximum -
				    axes[axis].minimum,
			    axes[axis].last);
	}

	return 0;
}

static int cmd_nack(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t command = NS2009_CMD_X;
	uint8_t data[2];
	uint16_t value;
	int ret;
	int recover_ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!device_is_ready(i2c0)) {
		shell_error(sh, "i2c0 is not ready");
		return -ENODEV;
	}

	/* 0x7f is reserved; this is a single known-absent target, not a scan. */
	ret = i2c_write_read(i2c0, NS2009_NACK_ADDR, &command, 1, data,
			      sizeof(data));
	shell_print(sh, "NACK probe 0x%02x -> %d (expected negative)",
		    NS2009_NACK_ADDR, ret);

	recover_ret = i2c_recover_bus(i2c0);
	shell_print(sh, "i2c_recover_bus -> %d", recover_ret);

	ret = ns2009_read(NS2009_CMD_X, &value);
	if (ret != 0) {
		shell_error(sh, "NS2009 read after NACK failed: %d", ret);
		return ret;
	}
	shell_print(sh, "NS2009 X after NACK/recovery = %u", value);

	return 0;
}

static int cmd_recover(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!device_is_ready(i2c0)) {
		shell_error(sh, "i2c0 is not ready");
		return -ENODEV;
	}

	ret = i2c_recover_bus(i2c0);
	shell_print(sh, "i2c_recover_bus -> %d", ret);
	return ret;
}

SHELL_CMD_ARG_REGISTER(i2c_ns2009, NULL,
		       "NS2009 X/Y/Z1 stable reads: i2c_ns2009 [count]",
		       cmd_ns2009, 1, 1);
SHELL_CMD_ARG_REGISTER(i2c_nack, NULL,
		       "Targeted NACK and recovery test at 0x7f",
		       cmd_nack, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_recover, NULL,
		       "Run TWI0 bus recovery",
		       cmd_recover, 1, 0);

int i2c_test_init(void)
{
	if (!device_is_ready(i2c0)) {
		printk("i2c0 is not ready\n");
		return -ENODEV;
	}

	printk("NS2009 test on i2c0 (0x%02x); commands: i2c_ns2009, "
	       "i2c_nack, i2c_recover, i2c_async, i2c_async_busy, "
	       "i2c_async_nack, i2c_long_read, i2c_multi, i2c_rates, "
	       "i2c_stall, i2c_async_stall, i2c_stats\n", NS2009_ADDR);
	return 0;
}
