/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * GPIO edge-interrupt self-test.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/sys_io.h>

#if CONFIG_GPIO_TEST_BANK == 0
#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))
#elif CONFIG_GPIO_TEST_BANK == 1
#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpiob))
#elif CONFIG_GPIO_TEST_BANK == 2
#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpioc))
#elif CONFIG_GPIO_TEST_BANK == 3
#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpiod))
#elif CONFIG_GPIO_TEST_BANK == 4
#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpioe))
#elif CONFIG_GPIO_TEST_BANK == 5
#define TEST_DEV DEVICE_DT_GET(DT_NODELABEL(gpiof))
#else
#error "CONFIG_GPIO_TEST_BANK must be 0..5"
#endif

#define TEST_PIN ((uint32_t)CONFIG_GPIO_TEST_PIN)
#define TEST_BANK_CHAR ('A' + CONFIG_GPIO_TEST_BANK)

/* Bank base + pull offset 0x1c; two bits per pin. */
#define TEST_BANK_BASE (0x01c20800U + (uint32_t)CONFIG_GPIO_TEST_BANK * 0x24U)
#define TEST_PULL_REG (TEST_BANK_BASE + 0x1cU + (TEST_PIN / 16U) * 4U)
#define TEST_PULL_SHIFT ((TEST_PIN % 16U) * 2U)
#define TEST_PULL_MASK (0x3U << TEST_PULL_SHIFT)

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

static void set_test_pull(uint32_t pull)
{
	uint32_t reg = sys_read32(TEST_PULL_REG);

	reg = (reg & ~TEST_PULL_MASK) | (pull << TEST_PULL_SHIFT);
	sys_write32(reg, TEST_PULL_REG);
}

static int run_edge_test(const struct shell *sh)
{
	const struct device *dev = TEST_DEV;
	int ret;
	int count;

	if (!device_is_ready(dev)) {
		shell_error(sh, "P%c%u: device not ready", TEST_BANK_CHAR, TEST_PIN);
		return -ENODEV;
	}

	ret = gpio_pin_configure(dev, TEST_PIN,
				 GPIO_INPUT | GPIO_PULL_UP);
	if (ret != 0) {
		shell_error(sh, "P%c%u: configure failed (%d)", TEST_BANK_CHAR, TEST_PIN, ret);
		return ret;
	}

	atomic_set(&irq_count, 0);
	gpio_init_callback(&irq_callback, gpio_irq_handler, BIT(TEST_PIN));

	ret = gpio_add_callback(dev, &irq_callback);
	if (ret != 0) {
		shell_error(sh, "P%c%u: add callback failed (%d)", TEST_BANK_CHAR, TEST_PIN, ret);
		return ret;
	}

	ret = gpio_pin_interrupt_configure(dev, TEST_PIN,
					   GPIO_INT_EDGE_BOTH);
	if (ret != 0) {
		shell_error(sh, "P%c%u: interrupt configure failed (%d)",
			    TEST_BANK_CHAR, TEST_PIN, ret);
		gpio_remove_callback(dev, &irq_callback);
		return ret;
	}

	/*
	 * Toggle the internal pull resistor to create falling and rising edges
	 * without external wiring. Writing the pull register directly is test
	 * stimulus; the GPIO API itself is used for the interrupt configuration
	 * above.
	 */
	for (int i = 0; i < 3; i++) {
		set_test_pull(2U);
		k_msleep(20);
		set_test_pull(1U);
		k_msleep(20);
	}

	(void)gpio_pin_interrupt_configure(dev, TEST_PIN, GPIO_INT_DISABLE);
	gpio_remove_callback(dev, &irq_callback);

	count = (int)atomic_get(&irq_count);
	shell_print(sh, "P%c%u edge-both: irq_count=%d",
		    TEST_BANK_CHAR, TEST_PIN, count);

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

SHELL_CMD_REGISTER(gpio_irq_test, NULL, "Test PE edge interrupts",
		   cmd_gpio_irq_test);
