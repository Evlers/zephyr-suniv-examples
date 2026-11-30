/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/sys_io.h>

#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpioe))
#define TEST_PIN 0U

/* PE bank base 0x01c20890 + pull offset 0x1c, pin 0 uses bits 1:0. */
#define PE0_PULL_REG 0x01c208acU
#define PE0_PULL_MASK 0x3U

static struct gpio_callback irq_callback;
static atomic_t irq_count;

static void gpio_irq_handler(const struct device *dev,
			     struct gpio_callback *callback, uint32_t pins)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(callback);
	ARG_UNUSED(pins);

	atomic_inc(&irq_count);
}

static void set_pe0_pull(uint32_t pull)
{
	uint32_t reg = sys_read32(PE0_PULL_REG);

	reg = (reg & ~PE0_PULL_MASK) | pull;
	sys_write32(reg, PE0_PULL_REG);
}

static int run_edge_test(const struct shell *sh)
{
	const struct device *dev = TEST_DEV;
	int ret;
	int count;

	if (!device_is_ready(dev)) {
		shell_error(sh, "PE0: device not ready");
		return -ENODEV;
	}

	ret = gpio_pin_configure(dev, TEST_PIN,
				 GPIO_INPUT | GPIO_PULL_UP);
	if (ret != 0) {
		shell_error(sh, "PE0: configure failed (%d)", ret);
		return ret;
	}

	atomic_set(&irq_count, 0);
	gpio_init_callback(&irq_callback, gpio_irq_handler, BIT(TEST_PIN));

	ret = gpio_add_callback(dev, &irq_callback);
	if (ret != 0) {
		shell_error(sh, "PE0: add callback failed (%d)", ret);
		return ret;
	}

	ret = gpio_pin_interrupt_configure(dev, TEST_PIN,
					   GPIO_INT_EDGE_BOTH);
	if (ret != 0) {
		shell_error(sh, "PE0: interrupt configure failed (%d)", ret);
		gpio_remove_callback(dev, &irq_callback);
		return ret;
	}

	/*
	 * PE0 is only on the header. Toggle the internal pull resistor to
	 * create falling and rising edges without external wiring. Writing the
	 * pull register directly is test stimulus; the GPIO API itself is used
	 * for the interrupt configuration above.
	 */
	for (int i = 0; i < 3; i++) {
		set_pe0_pull(2U);
		k_msleep(20);
		set_pe0_pull(1U);
		k_msleep(20);
	}

	(void)gpio_pin_interrupt_configure(dev, TEST_PIN, GPIO_INT_DISABLE);
	gpio_remove_callback(dev, &irq_callback);

	count = (int)atomic_get(&irq_count);
	shell_print(sh, "PE0 edge-both: irq_count=%d", count);

	/* Leave the pin in a benign input state. */
	(void)gpio_pin_configure(dev, TEST_PIN, GPIO_INPUT | GPIO_PULL_UP);

	return count >= 2 ? 0 : -EIO;
}

static int cmd_gpio_irq_test(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return run_edge_test(sh);
}

SHELL_CMD_REGISTER(gpio_irq_test, NULL, "Test PE0 edge interrupts",
		   cmd_gpio_irq_test);
