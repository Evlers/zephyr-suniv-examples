/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * GT911 configuration override for the Evlers Reel panel module.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>

#if DT_HAS_COMPAT_STATUS_OKAY(goodix_gt911)
#define GT911_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(goodix_gt911)

/*
 * The GT911 exposes its configuration block at 0x8047: 184 data bytes, the
 * checksum at 0x80FF and the Config_Fresh trigger at 0x8100.  The Zephyr
 * driver already reads and rewrites this block at init to program the touch
 * point count, so the block has to be read back, patched and written with a
 * new checksum here.
 *
 * 0x8056 is Refresh_Rate: the controller reports coordinates every
 * 5 + N ms.  The Evlers Reel module ships with N = 15; N = 5 is the
 * controller's 100 Hz setting and the driver then sees one report about
 * every 20 ms instead of about every 40 ms.
 */
#define GT911_REG_CONFIG        0x8047U
#define GT911_CONFIG_DATA_SIZE  184U
#define GT911_CONFIG_READ_SIZE  (GT911_CONFIG_DATA_SIZE + 2U)
#define GT911_CONFIG_FRESH      1U
#define GT911_REFRESH_RATE_OFFSET (0x8056U - GT911_REG_CONFIG)

#if DT_NODE_HAS_STATUS(GT911_NODE, okay) && \
	defined(CONFIG_LV_Z_SUNIV_GT911_REFRESH_RATE) && \
	(CONFIG_LV_Z_SUNIV_GT911_REFRESH_RATE > 0)
static const struct i2c_dt_spec gt911_bus = I2C_DT_SPEC_GET(GT911_NODE);

static uint8_t gt911_config_checksum(const uint8_t *cfg)
{
	uint8_t sum = 0U;

	for (uint32_t i = 0U; i < GT911_CONFIG_DATA_SIZE; i++) {
		sum += cfg[i];
	}

	return (uint8_t)(~sum + 1U);
}

static int gt911_config_read(uint8_t *cfg)
{
	uint8_t reg[2];

	if (!i2c_is_ready_dt(&gt911_bus)) {
		return -ENODEV;
	}

	sys_put_be16(GT911_REG_CONFIG, reg);
	return i2c_write_read(gt911_bus.bus, gt911_bus.addr, reg, sizeof(reg),
			      cfg, GT911_CONFIG_READ_SIZE);
}

static int gt911_config_override_init(void)
{
	uint8_t cfg[GT911_CONFIG_READ_SIZE];
	uint8_t buf[2U + GT911_CONFIG_READ_SIZE];
	uint8_t old_rate;
	uint32_t new_rate = CONFIG_LV_Z_SUNIV_GT911_REFRESH_RATE;
	int ret;

	ret = gt911_config_read(cfg);
	if (ret != 0) {
		printk("gt911: config read failed (%d)\n", ret);
		return ret;
	}

	if (cfg[GT911_CONFIG_DATA_SIZE] != gt911_config_checksum(cfg)) {
		printk("gt911: config checksum mismatch, rate not changed\n");
		return -EIO;
	}

	if (cfg[0] < 0x40U) {
		/* Older config layouts place Refresh_Rate at a different
		 * offset; leave those modules untouched. */
		printk("gt911: config version 0x%02x predates the 0x8056 layout\n",
		       cfg[0]);
		return -ENOTSUP;
	}

	old_rate = cfg[GT911_REFRESH_RATE_OFFSET];
	if (old_rate == new_rate) {
		printk("gt911: report rate N=%u (%u Hz)\n", old_rate,
		       1000U / (5U + old_rate));
		return 0;
	}

	cfg[GT911_REFRESH_RATE_OFFSET] = (uint8_t)new_rate;
	cfg[GT911_CONFIG_DATA_SIZE] = gt911_config_checksum(cfg);
	cfg[GT911_CONFIG_DATA_SIZE + 1U] = GT911_CONFIG_FRESH;

	sys_put_be16(GT911_REG_CONFIG, buf);
	memcpy(buf + 2U, cfg, sizeof(cfg));
	ret = i2c_write(gt911_bus.bus, buf, sizeof(buf), gt911_bus.addr);
	if (ret != 0) {
		printk("gt911: config write failed (%d)\n", ret);
		return ret;
	}

	printk("gt911: report rate N=%u -> %u (%u -> %u Hz)\n", old_rate,
	       new_rate, 1000U / (5U + old_rate), 1000U / (5U + new_rate));
	return 0;
}

/*
 * The GT911 input driver probes at POST_KERNEL priority 95 and programs the
 * config block; patch it afterwards, still before the application starts.
 */
SYS_INIT(gt911_config_override_init, POST_KERNEL, 97);
#endif
#endif /* DT_HAS_COMPAT_STATUS_OKAY(goodix_gt911) */
