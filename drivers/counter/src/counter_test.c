/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * suniv timer1/timer2 counter test.
 *
 * timer1 is read-only and backs the system clocksource; timer2 is a
 * general-purpose counter with one alarm channel.
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

static const struct device *const timer1 = DEVICE_DT_GET(DT_NODELABEL(timer1));
static const struct device *const timer2 = DEVICE_DT_GET(DT_NODELABEL(timer2));
static K_SEM_DEFINE(alarm_sem, 0, 1);

static void alarm_cb(const struct device *dev, uint8_t chan_id, uint32_t ticks, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(chan_id);
	ARG_UNUSED(ticks);
	ARG_UNUSED(user_data);

	k_sem_give(&alarm_sem);
}

static int cmd_counter_info(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	const struct device *devs[] = {timer1, timer2};

	for (size_t i = 0U; i < ARRAY_SIZE(devs); i++) {
		const struct device *dev = devs[i];
		uint32_t value = 0U;

		if (!device_is_ready(dev)) {
			shell_error(sh, "%s: not ready", dev->name);
			continue;
		}

		counter_get_value(dev, &value);
		shell_print(sh, "%s: freq=%u Hz channels=%u top=0x%08x value=%u max_top=0x%08x",
			    dev->name, counter_get_frequency(dev), counter_get_num_of_channels(dev),
			    counter_get_top_value(dev), value, counter_get_max_top_value(dev));
	}

	shell_print(sh, "timer1 counter_start -> %d (expected -ENOTSUP)", counter_start(timer1));
	shell_print(sh, "timer1 counter_set_top_value -> %d (expected -ENOTSUP)",
		    counter_set_top_value(timer1, &(struct counter_top_cfg){.ticks = 1000U}));

	return 0;
}

static int cmd_counter_read(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	uint32_t before;
	uint32_t after;
	uint32_t value;
	int ret;

	ret = counter_get_value(timer1, &before);
	if (ret != 0) {
		shell_error(sh, "timer1 read failed: %d", ret);
		return ret;
	}

	k_busy_wait(1000);

	ret = counter_get_value(timer1, &after);
	if (ret != 0) {
		shell_error(sh, "timer1 read failed: %d", ret);
		return ret;
	}

	shell_print(sh, "timer1 1 ms delta: %u cycles (12 MHz expected ~12000)", after - before);

	counter_stop(timer2);
	ret = counter_start(timer2);
	if (ret != 0 && ret != -EALREADY) {
		shell_error(sh, "timer2 start failed: %d", ret);
		return ret;
	}

	k_busy_wait(1000);
	ret = counter_get_value(timer2, &value);
	if (ret != 0) {
		shell_error(sh, "timer2 read failed: %d", ret);
		return ret;
	}

	shell_print(sh, "timer2 1 ms elapsed: %u cycles (12 MHz expected ~12000)", value);
	counter_stop(timer2);

	return 0;
}

static int cmd_counter_alarm(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t delay_ms = 10U;
	uint32_t ticks;
	uint32_t before;
	uint32_t after;
	int ret = 0;

	if (argc > 1) {
		delay_ms = shell_strtoul(argv[1], 10, &ret);
		if (ret != 0) {
			shell_error(sh, "invalid delay");
			return -EINVAL;
		}
	}

	ticks = counter_us_to_ticks(timer2, (uint64_t)delay_ms * USEC_PER_MSEC);
	if (ticks == 0U || ticks > counter_get_max_top_value(timer2)) {
		shell_error(sh, "delay out of range");
		return -ERANGE;
	}

	counter_stop(timer2);
	k_sem_reset(&alarm_sem);
	counter_get_value(timer1, &before);

	ret = counter_start(timer2);
	if (ret != 0 && ret != -EALREADY) {
		shell_error(sh, "timer2 start failed: %d", ret);
		return ret;
	}

	ret = counter_set_channel_alarm(timer2, 0U,
					&(struct counter_alarm_cfg){
						.callback = alarm_cb,
						.ticks = ticks,
						.flags = 0U,
					});
	if (ret != 0) {
		shell_error(sh, "timer2 alarm failed: %d", ret);
		counter_stop(timer2);
		return ret;
	}

	ret = k_sem_take(&alarm_sem, K_MSEC(2000));
	counter_get_value(timer1, &after);

	if (ret != 0) {
		shell_error(sh, "timer2 alarm timeout");
		counter_stop(timer2);
		return ret;
	}

	shell_print(sh, "timer2 alarm: %u us requested, %u cycles, callback after %u cycles",
		    delay_ms * 1000U, ticks, after - before);
	counter_stop(timer2);

	return 0;
}

SHELL_CMD_REGISTER(counter_info, NULL, "Show timer1/timer2 counter devices", cmd_counter_info);
SHELL_CMD_REGISTER(counter_read, NULL, "Read timer1/timer2 counter values", cmd_counter_read);
SHELL_CMD_ARG_REGISTER(counter_alarm, NULL, "timer2 one-shot alarm in milliseconds",
		       cmd_counter_alarm, 1, 1);
