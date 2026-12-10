/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bus and on-chip peripheral backend: console UART, TWI0, DMA and GPIO.
 * All checks are read-only except the self-contained DMA memory copy, which
 * does not touch any peripheral or storage.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/dma.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include "reel_backend.h"
#include "reel_internal.h"

/* ------------------------------------------------------------------------- */
/* UART2 (console)                                                           */
/* ------------------------------------------------------------------------- */

#if IS_ENABLED(CONFIG_SERIAL) && DT_HAS_CHOSEN(zephyr_console)
#define REEL_HAS_UART2 1
static const struct device *const uart2_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
#else
#define REEL_HAS_UART2 0
#endif

void reel_cap_uart2(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "uart2" };

#if REEL_HAS_UART2
	if (!device_is_ready(uart2_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "console UART device not ready";
		cap->device = uart2_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = uart2_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_SERIAL not enabled or no chosen console";
#endif
}

int reel_uart2_get_info(struct reel_uart_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

#if REEL_HAS_UART2
	struct uart_config cfg;
	int ret;

	if (!device_is_ready(uart2_dev)) {
		return -ENODEV;
	}

	ret = uart_config_get(uart2_dev, &cfg);
	if (ret != 0) {
		return ret;
	}

	out->baudrate = cfg.baudrate;
	out->data_bits = cfg.data_bits == UART_CFG_DATA_BITS_5 ? 5U :
			 cfg.data_bits == UART_CFG_DATA_BITS_6 ? 6U :
			 cfg.data_bits == UART_CFG_DATA_BITS_7 ? 7U : 8U;
	out->stop_bits = cfg.stop_bits == UART_CFG_STOP_BITS_1 ? 1U : 2U;
	out->parity = cfg.parity == UART_CFG_PARITY_NONE ? 0U :
		      cfg.parity == UART_CFG_PARITY_ODD ? 1U : 2U;

	return 0;
#else
	ARG_UNUSED(out);
	return -ENOTSUP;
#endif
}

int reel_quick_uart2(const char **detail)
{
#if REEL_HAS_UART2
	struct reel_uart_info info;
	int ret = reel_uart2_get_info(&info);

	if (ret != 0) {
		*detail = "console UART configuration unavailable";
		return ret;
	}

	*detail = "console UART configuration OK; no loopback is wired";
	return 0;
#else
	*detail = "CONFIG_SERIAL not enabled or no chosen console";
	return -ENOTSUP;
#endif
}

/* ------------------------------------------------------------------------- */
/* TWI0                                                                      */
/* ------------------------------------------------------------------------- */

#if IS_ENABLED(CONFIG_I2C) && DT_NODE_HAS_STATUS(DT_NODELABEL(i2c0), okay)
#define REEL_HAS_TWI0 1
static const struct device *const i2c0_dev = DEVICE_DT_GET(DT_NODELABEL(i2c0));
#else
#define REEL_HAS_TWI0 0
#endif

#if IS_ENABLED(CONFIG_CHARGER_BQ24259) && DT_NODE_HAS_STATUS(DT_NODELABEL(bq24259), okay)
#define REEL_HAS_BQ 1
static const struct i2c_dt_spec bq_i2c = I2C_DT_SPEC_GET(DT_NODELABEL(bq24259));
#else
#define REEL_HAS_BQ 0
#endif

#if IS_ENABLED(CONFIG_FUEL_GAUGE_MAX17055) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(max17055), okay)
#define REEL_HAS_FG 1
static const struct i2c_dt_spec fg_i2c = I2C_DT_SPEC_GET(DT_NODELABEL(max17055));
#else
#define REEL_HAS_FG 0
#endif

#if IS_ENABLED(CONFIG_INPUT_GT911) && DT_HAS_CHOSEN(zephyr_touch)
#define REEL_HAS_GT911 1
#define GT911_ADDR DT_REG_ADDR(DT_CHOSEN(zephyr_touch))
#else
#define REEL_HAS_GT911 0
#endif

void reel_cap_twi0(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "twi0" };

#if REEL_HAS_TWI0
	if (!device_is_ready(i2c0_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "TWI0 device not ready";
		cap->device = i2c0_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = i2c0_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_I2C not enabled or i2c0 node disabled";
#endif
}

int reel_i2c_scan(uint8_t *addrs, size_t capacity, size_t *count)
{
#if REEL_HAS_TWI0
	size_t found = 0U;

	if (addrs == NULL || count == NULL) {
		return -EINVAL;
	}
	if (!device_is_ready(i2c0_dev)) {
		return -ENODEV;
	}

	for (uint16_t addr = 0x08U; addr <= 0x77U; addr++) {
		if (i2c_write(i2c0_dev, NULL, 0U, addr) == 0) {
			if (found < capacity) {
				addrs[found++] = (uint8_t)addr;
			}
		}
	}

	*count = found;
	return 0;
#else
	ARG_UNUSED(addrs);
	ARG_UNUSED(capacity);
	ARG_UNUSED(count);
	return -ENOTSUP;
#endif
}

int reel_i2c_probe_board(struct reel_i2c_presence *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

	*out = (struct reel_i2c_presence){0};

#if REEL_HAS_TWI0
	if (!device_is_ready(i2c0_dev)) {
		return -ENODEV;
	}

#if REEL_HAS_BQ
	{
		uint8_t vendor = 0U;

		out->charger = i2c_reg_read_byte_dt(&bq_i2c, 0x0aU, &vendor) == 0;
	}
#endif

#if REEL_HAS_FG
	{
		uint8_t name[2];

		if (i2c_burst_read_dt(&fg_i2c, 0x21U, name, sizeof(name)) == 0) {
			uint16_t devname = (uint16_t)name[0] | ((uint16_t)name[1] << 8);

			out->fuel_gauge = devname == 0x4010U;
		}
	}
#endif

#if REEL_HAS_GT911
	{
		static const uint8_t product_id_reg[2] = { 0x81U, 0x40U };
		uint8_t product_id[2];

		out->touch = i2c_write_read(i2c0_dev, GT911_ADDR, product_id_reg,
					    sizeof(product_id_reg), product_id,
					    sizeof(product_id)) == 0;
	}
#endif

	return 0;
#else
	return -ENOTSUP;
#endif
}

int reel_quick_twi0(const char **detail)
{
#if REEL_HAS_TWI0
	struct reel_i2c_presence presence;
	int ret = reel_i2c_probe_board(&presence);

	if (ret != 0) {
		*detail = "TWI0 transaction failed";
		return ret;
	}

	if (!presence.charger && !presence.fuel_gauge) {
		*detail = "neither BQ24259 nor MAX17055 responded";
		return -EIO;
	}
	if (!presence.charger) {
		*detail = "BQ24259 did not respond";
		return -EIO;
	}
	if (!presence.fuel_gauge) {
		*detail = "MAX17055 did not respond";
		return -EIO;
	}
	if (REEL_HAS_GT911 && !presence.touch) {
		*detail = "GT911 did not respond";
		return -EIO;
	}

	*detail = "BQ24259, MAX17055 and GT911 responded";
	return 0;
#else
	*detail = "CONFIG_I2C not enabled or i2c0 node disabled";
	return -ENOTSUP;
#endif
}

/* ------------------------------------------------------------------------- */
/* DMA                                                                       */
/* ------------------------------------------------------------------------- */

#if IS_ENABLED(CONFIG_DMA) && DT_NODE_HAS_STATUS(DT_NODELABEL(dma), okay)
#define REEL_HAS_DMA 1
#define DMA_TEST_CHANNEL 0U
#define DMA_TEST_MAX 4096U

static const struct device *const dma_dev = DEVICE_DT_GET(DT_NODELABEL(dma));
static uint8_t dma_src[DMA_TEST_MAX] __aligned(32);
static uint8_t dma_dst[DMA_TEST_MAX] __aligned(32);
static K_SEM_DEFINE(dma_done_sem, 0, 1);

static void dma_done_cb(const struct device *dev, void *user_data,
			uint32_t channel, int status)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);
	ARG_UNUSED(channel);
	ARG_UNUSED(status);

	k_sem_give(&dma_done_sem);
}
#else
#define REEL_HAS_DMA 0
#endif

void reel_cap_dma(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "dma" };

#if REEL_HAS_DMA
	if (!device_is_ready(dma_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "DMA controller not ready";
		cap->device = dma_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = dma_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_DMA not enabled or dma node disabled";
#endif
}

int reel_dma_copy_test(size_t bytes, struct reel_dma_test_result *out)
{
#if REEL_HAS_DMA
	struct dma_block_config block = {0};
	struct dma_config config = {0};
	int64_t start_ms;
	int ret;

	if (bytes == 0U || bytes > DMA_TEST_MAX) {
		return -EINVAL;
	}
	if (!device_is_ready(dma_dev)) {
		return -ENODEV;
	}
	if (k_mutex_lock(&reel_dma_busy_lock, K_NO_WAIT) != 0) {
		return -EBUSY;
	}

	for (size_t i = 0U; i < bytes; i++) {
		dma_src[i] = (uint8_t)(i * 3U + 1U);
	}
	memset(dma_dst, 0, bytes);

#if IS_ENABLED(CONFIG_CACHE_MANAGEMENT)
	sys_cache_data_flush_range(dma_src, ROUND_UP(bytes, 32U));
	sys_cache_data_invd_range(dma_dst, ROUND_UP(bytes, 32U));
#endif

	block.source_address = (uint32_t)(uintptr_t)dma_src;
	block.dest_address = (uint32_t)(uintptr_t)dma_dst;
	block.block_size = (uint32_t)bytes;
	block.source_addr_adj = DMA_ADDR_ADJ_INCREMENT;
	block.dest_addr_adj = DMA_ADDR_ADJ_INCREMENT;

	config.channel_direction = MEMORY_TO_MEMORY;
	config.source_data_size = 1U;
	config.dest_data_size = 1U;
	config.source_burst_length = 1U;
	config.dest_burst_length = 1U;
	config.block_count = 1U;
	config.head_block = &block;
	config.dma_callback = dma_done_cb;

	start_ms = k_uptime_get();
	k_sem_reset(&dma_done_sem);
	ret = dma_config(dma_dev, DMA_TEST_CHANNEL, &config);
	if (ret == 0) {
		ret = dma_start(dma_dev, DMA_TEST_CHANNEL);
	}
	if (ret == 0) {
		ret = k_sem_take(&dma_done_sem, K_MSEC(1000));
	}
	if (ret == 0) {
#if IS_ENABLED(CONFIG_CACHE_MANAGEMENT)
		sys_cache_data_invd_range(dma_dst, ROUND_UP(bytes, 32U));
#endif
		ret = memcmp(dma_src, dma_dst, bytes) == 0 ? 0 : -EIO;
	}

	if (ret == 0 && out != NULL) {
		out->bytes = bytes;
		out->elapsed_ms = (uint32_t)(k_uptime_get() - start_ms);
	}

	k_mutex_unlock(&reel_dma_busy_lock);
	return ret;
#else
	ARG_UNUSED(bytes);
	ARG_UNUSED(out);
	return -ENOTSUP;
#endif
}

int reel_quick_dma(const char **detail)
{
#if REEL_HAS_DMA
	struct reel_dma_test_result result;
	int ret = reel_dma_copy_test(4096U, &result);

	if (ret != 0) {
		*detail = "memory-to-memory DMA copy failed";
		return ret;
	}

	*detail = "4096-byte memory-to-memory copy OK";
	return 0;
#else
	*detail = "CONFIG_DMA not enabled or dma node disabled";
	return -ENOTSUP;
#endif
}

/* ------------------------------------------------------------------------- */
/* GPIO                                                                      */
/* ------------------------------------------------------------------------- */

#if IS_ENABLED(CONFIG_GPIO)
#define REEL_HAS_GPIO 1
static const struct device *const gpio_banks[] = {
	DEVICE_DT_GET(DT_NODELABEL(gpioa)),
	DEVICE_DT_GET(DT_NODELABEL(gpiob)),
	DEVICE_DT_GET(DT_NODELABEL(gpioc)),
	DEVICE_DT_GET(DT_NODELABEL(gpiod)),
	DEVICE_DT_GET(DT_NODELABEL(gpioe)),
	DEVICE_DT_GET(DT_NODELABEL(gpiof)),
};
#else
#define REEL_HAS_GPIO 0
#endif

void reel_cap_gpio(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "gpio" };

#if REEL_HAS_GPIO
	cap->avail = REEL_AVAIL_READY;
	cap->device = "gpioa-gpiof";
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_GPIO not enabled";
#endif
}

int reel_gpio_get_info(struct reel_gpio_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

	*out = (struct reel_gpio_info){0};

#if REEL_HAS_GPIO
	for (size_t i = 0U; i < ARRAY_SIZE(gpio_banks); i++) {
		if (device_is_ready(gpio_banks[i])) {
			out->banks_ready |= BIT(i);
		}
	}

	if (device_is_ready(gpio_banks[4])) {
		/* Raw levels; pinmux and bias are owned by the consuming drivers. */
		out->card_detect = gpio_pin_get_raw(gpio_banks[4], 4) > 0;
		out->pwr_int = gpio_pin_get_raw(gpio_banks[4], 3) > 0;
		out->touch_int = gpio_pin_get_raw(gpio_banks[4], 10) > 0;
	}

	return 0;
#else
	return -ENOTSUP;
#endif
}

int reel_quick_gpio(const char **detail)
{
#if REEL_HAS_GPIO
	struct reel_gpio_info info;
	int ret = reel_gpio_get_info(&info);

	if (ret != 0) {
		*detail = "GPIO banks unavailable";
		return ret;
	}
	if (info.banks_ready != BIT(6) - 1U) {
		*detail = "not all six GPIO banks are ready";
		return -EIO;
	}

	*detail = "PA-PF banks ready; input levels read";
	return 0;
#else
	*detail = "CONFIG_GPIO not enabled";
	return -ENOTSUP;
#endif
}
