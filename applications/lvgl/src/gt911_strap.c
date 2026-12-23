/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * GT911 I2C address strap for the shared panel reset.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>

#if DT_HAS_COMPAT_STATUS_OKAY(goodix_gt911)
#define GT911_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(goodix_gt911)

/*
 * The panel and the GT911 touch controller share the active-low reset on
 * PE9.  The panel control driver owns that line and initializes at
 * POST_KERNEL priority 90.  The GT911 latches its I2C address on the reset
 * rising edge: INT high selects 0x14, INT low selects 0x5D.
 *
 * This panel must run at 0x5D.  At 0x14 the controller reports an empty
 * configuration block and never scans for touches, so the shared reset has
 * to see the touch INT line low.
 *
 * Drive the GT911 INT line (PE10) low from this SYS_INIT: it runs at
 * priority 89, after the GPIO driver and before the panel reset at 90.
 * The GT911 input driver releases the line and probes the controller at
 * priority 95.  Keep the 89 < 90 < 95 order when changing any of the three
 * init priorities.
 */
#if DT_NODE_HAS_PROP(GT911_NODE, irq_gpios) && !DT_NODE_HAS_PROP(GT911_NODE, reset_gpios)
static int gt911_addr_strap_init(void)
{
	const struct gpio_dt_spec int_gpio =
		GPIO_DT_SPEC_GET(GT911_NODE, irq_gpios);
	int ret;

	if (!gpio_is_ready_dt(&int_gpio)) {
		return -ENODEV;
	}

	/*
	 * The touch node has no reset-gpios: PE9 belongs to the panel driver,
	 * so this only straps the address, it does not reset the controller.
	 */
	ret = gpio_pin_configure_dt(&int_gpio, GPIO_OUTPUT);
	if (ret != 0) {
		return ret;
	}

	return gpio_pin_set_raw(int_gpio.port, int_gpio.pin, 0);
}

SYS_INIT(gt911_addr_strap_init, POST_KERNEL, 89);
#endif
#endif /* DT_HAS_COMPAT_STATUS_OKAY(goodix_gt911) */
