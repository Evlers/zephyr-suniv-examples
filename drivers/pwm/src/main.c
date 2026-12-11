/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel backlight PWM acceptance entry.  The backlight descriptor lives in
 * the board devicetree, so this sample exercises the same PWM channel and
 * polarity that the display driver uses.
 */

#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>

#include "app_watchdog.h"

static const struct pwm_dt_spec backlight = PWM_DT_SPEC_GET(DT_NODELABEL(backlight));
static uint8_t brightness;

static int pwm_apply_percent(uint8_t percent)
{
	uint64_t pulse;

	if (percent > 100U) {
		return -EINVAL;
	}

	pulse = (backlight.period * percent) / 100U;
	if (percent != 0U && pulse == 0U) {
		pulse = 1U;
	}
	return pwm_set_dt(&backlight, backlight.period, pulse);
}

static int cmd_info(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "device: %s", backlight.dev->name);
	shell_print(sh, "channel: %u period: %u ns flags: 0x%x",
		    backlight.channel, backlight.period, backlight.flags);
	shell_print(sh, "ready: %s brightness: %u%%",
		    pwm_is_ready_dt(&backlight) ? "yes" : "no", brightness);

	return 0;
}

static int cmd_set(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long percent;
	int ret;

	if (argc != 2U) {
		shell_error(sh, "usage: pwm_test set <0..100>");
		return -EINVAL;
	}
	percent = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || percent > 100UL) {
		shell_error(sh, "invalid brightness: %s", argv[1]);
		return -EINVAL;
	}

	ret = pwm_apply_percent((uint8_t)percent);
	if (ret != 0) {
		shell_error(sh, "pwm_set failed: %d", ret);
		return ret;
	}
	brightness = (uint8_t)percent;
	shell_print(sh, "brightness: %u%%", brightness);
	return 0;
}

static int cmd_off(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	int ret = pwm_set_dt(&backlight, backlight.period, 0U);

	if (ret != 0) {
		shell_error(sh, "pwm_set(0) failed: %d", ret);
		return ret;
	}
	brightness = 0U;
	shell_print(sh, "backlight off");
	return 0;
}

static int cmd_sweep(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (uint8_t percent = 0U; percent <= 100U; percent += 10U) {
		int ret = pwm_apply_percent(percent);

		if (ret != 0) {
			shell_error(sh, "sweep failed at %u%%: %d", percent, ret);
			return ret;
		}
		brightness = percent;
		k_msleep(200);
	}
	(void)pwm_apply_percent(brightness);
	shell_print(sh, "sweep done at %u%%", brightness);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(pwm_test_cmds,
	SHELL_CMD(info, NULL, "Show backlight PWM configuration", cmd_info),
	SHELL_CMD_ARG(set, NULL, "Set brightness: pwm_test set <0..100>",
		      cmd_set, 2, 0),
	SHELL_CMD(off, NULL, "Gate the backlight off", cmd_off),
	SHELL_CMD(sweep, NULL, "Ramp brightness up and back", cmd_sweep),
	SHELL_SUBCMD_SET_END
);

SHELL_CMD_REGISTER(pwm_test, &pwm_test_cmds, "Suniv backlight PWM test", NULL);

int main(void)
{
	printk("Suniv backlight PWM test\n");
	printk("Commands: pwm_test info|set <0..100>|off|sweep\n");

	if (!pwm_is_ready_dt(&backlight)) {
		printk("backlight PWM is not ready\n");
		return 0;
	}

	/* Start from the safe off state before the first brightness command. */
	(void)pwm_set_dt(&backlight, backlight.period, 0U);
	printk("backlight off\n");

	app_watchdog_run();
	return 0;
}
