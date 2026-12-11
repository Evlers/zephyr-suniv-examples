/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * TWI0 / NS2009 test application.
 *
 * The MangoPi R3 schematic places an NS2009 4-wire resistive touch
 * controller at U6 on TWI0 (PD0/PD12, 3.3 V, 10K SDA/SCL pull-ups). The
 * NS2009 has no identification register; its X/Y/Z1 ADC commands are used as
 * stable, side-effect-free read targets. The GT911 on the LCD FPC connector
 * is not assumed to be populated.
 */

#include <zephyr/device.h>

#include "app_watchdog.h"

extern int i2c_test_init(void);
extern int irq_test_init(void);

int main(void)
{
	int ret = i2c_test_init();

	if (ret != 0) {
		return ret;
	}

	ret = irq_test_init();

	app_watchdog_run();
	return ret;
}
