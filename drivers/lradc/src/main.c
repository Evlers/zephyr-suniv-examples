/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * LRADC voltage example.
 */

#include <stdint.h>

#include <zephyr/drivers/adc.h>
#include <zephyr/sys/printk.h>

#include "app_watchdog.h"

static const struct adc_dt_spec lradc = ADC_DT_SPEC_GET(DT_PATH(zephyr_user));

int main(void)
{
	uint16_t raw;
	struct adc_sequence sequence = {
		.buffer = &raw,
		.buffer_size = sizeof(raw),
	};
	int32_t millivolts;
	int ret;

	printk("Suniv LRADC sample (%s)\n", CONFIG_BOARD_TARGET);

	if (!adc_is_ready_dt(&lradc)) {
		printk("LRADC is not ready\n");
		return 0;
	}

	ret = adc_channel_setup_dt(&lradc);
	if (ret == 0) {
		ret = adc_sequence_init_dt(&lradc, &sequence);
	}
	if (ret != 0) {
		printk("LRADC configuration failed: %d\n", ret);
		return 0;
	}

	ret = adc_read_dt(&lradc, &sequence);
	if (ret != 0) {
		printk("LRADC read failed: %d\n", ret);
	} else {
		millivolts = raw;
		ret = adc_raw_to_millivolts_dt(&lradc, &millivolts);
		if (ret == 0) {
			printk("LRADC raw=%u, nominal %d mV\n", raw, millivolts);
		}
	}

	printk("Shell: adc %s resolution 6\n", lradc.dev->name);
	printk("       adc %s read 0\n", lradc.dev->name);

	app_watchdog_run();
	return 0;
}
