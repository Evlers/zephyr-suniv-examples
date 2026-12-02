/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bring-up diagnostic: read the SPI NOR JEDEC ID through the raw SPI API,
 * bypassing the flash driver, to separate SPI controller problems from
 * spi_nor/SFDP problems.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/sys_io.h>

#include <stdlib.h>
#include <string.h>

#define SPI_TX_TEST_MAX 8192U

#define SUNIV_SPI0_BASE   0x01c05000U
#define SUNIV_PIO_PC_CFG0 0x01c20848U
#define SUNIV_PIO_PC_DAT  0x01c20858U
#define SUNIV_PIO_PC_DRV0 0x01c2085cU
#define SUNIV_PIO_PC_PUL0 0x01c20864U

static void dump_regs(const struct shell *sh)
{
	shell_print(sh, "pio cfg=%08x dat=%08x drv=%08x pul=%08x", sys_read32(SUNIV_PIO_PC_CFG0),
		    sys_read32(SUNIV_PIO_PC_DAT), sys_read32(SUNIV_PIO_PC_DRV0),
		    sys_read32(SUNIV_PIO_PC_PUL0));
	shell_print(sh, "spi gcr=%08x tcr=%08x isr=%08x fsr=%08x",
		    sys_read32(SUNIV_SPI0_BASE + 0x04), sys_read32(SUNIV_SPI0_BASE + 0x08),
		    sys_read32(SUNIV_SPI0_BASE + 0x14), sys_read32(SUNIV_SPI0_BASE + 0x1c));
	shell_print(sh, "spi ccr=%08x mbc=%08x mtc=%08x bcc=%08x",
		    sys_read32(SUNIV_SPI0_BASE + 0x24), sys_read32(SUNIV_SPI0_BASE + 0x30),
		    sys_read32(SUNIV_SPI0_BASE + 0x34), sys_read32(SUNIV_SPI0_BASE + 0x38));
}

static int spi_read_id(const struct shell *sh, uint32_t hz)
{
	static const struct spi_dt_spec bus =
		SPI_DT_SPEC_GET(DT_NODELABEL(flash0), SPI_OP_MODE_CONTROLLER | SPI_WORD_SET(8));
	struct spi_config config = bus.config;
	uint8_t tx_data[4] = {0x9fU, 0x00U, 0x00U, 0x00U};
	uint8_t rx_data[4] = {0U};
	struct spi_buf tx_buf = {.buf = tx_data, .len = sizeof(tx_data)};
	struct spi_buf rx_buf = {.buf = rx_data, .len = sizeof(rx_data)};
	const struct spi_buf_set tx = {.buffers = &tx_buf, .count = 1};
	const struct spi_buf_set rx = {.buffers = &rx_buf, .count = 1};
	int ret;

	if (!spi_is_ready_dt(&bus)) {
		shell_print(sh, "spi bus not ready");
		return -ENODEV;
	}

	config.frequency = hz;
	ret = spi_transceive(bus.bus, &config, &tx, &rx);
	shell_print(sh, "spi %u Hz ret=%d rx=%02x %02x %02x %02x", hz, ret, rx_data[0], rx_data[1],
		    rx_data[2], rx_data[3]);
	dump_regs(sh);

	return 0;
}

static int cmd_spi_id(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return spi_read_id(sh, 50000000U);
}

static int cmd_spi_id_slow(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	return spi_read_id(sh, 1000000U);
}

static int cmd_spi_tx_test(const struct shell *sh, size_t argc, char **argv)
{
	static const struct spi_dt_spec bus =
		SPI_DT_SPEC_GET(DT_NODELABEL(flash0), SPI_OP_MODE_CONTROLLER | SPI_WORD_SET(8));
	static uint8_t tx_data[4U + SPI_TX_TEST_MAX];
	struct spi_config config = bus.config;
	struct spi_buf tx_buf;
	const struct spi_buf_set tx = {.buffers = &tx_buf, .count = 1};
	unsigned long dummy = 0U;
	char *endptr;
	int ret;

	if (!spi_is_ready_dt(&bus)) {
		shell_print(sh, "spi bus not ready");
		return -ENODEV;
	}

	if (argc > 1) {
		dummy = strtoul(argv[1], &endptr, 0);
		if (*endptr != '\0' || dummy > SPI_TX_TEST_MAX) {
			shell_error(sh, "dummy bytes must be 0..%u", SPI_TX_TEST_MAX);
			return -EINVAL;
		}
	}

	/* 0x03 read from 0x100000; the returned data is discarded via DHB. */
	tx_data[0] = 0x03U;
	tx_data[1] = 0x10U;
	tx_data[2] = 0x00U;
	tx_data[3] = 0x00U;
	memset(&tx_data[4], 0xff, dummy);

	tx_buf.buf = tx_data;
	tx_buf.len = 4U + dummy;
	config.frequency = 50000000U;

	ret = spi_write(bus.bus, &config, &tx);
	shell_print(sh, "SPI TX test: dummy=%lu total=%lu ret=%d", dummy, 4UL + dummy, ret);

	return ret;
}

static int cmd_spi_duplex_test(const struct shell *sh, size_t argc, char **argv)
{
	static const struct spi_dt_spec bus =
		SPI_DT_SPEC_GET(DT_NODELABEL(flash0), SPI_OP_MODE_CONTROLLER | SPI_WORD_SET(8));
	static uint8_t tx_data[SPI_TX_TEST_MAX];
	static uint8_t rx_data[SPI_TX_TEST_MAX];
	struct spi_config config = bus.config;
	struct spi_buf tx_buf;
	struct spi_buf rx_buf;
	const struct spi_buf_set tx = {.buffers = &tx_buf, .count = 1};
	const struct spi_buf_set rx = {.buffers = &rx_buf, .count = 1};
	unsigned long len = 1024U;
	char *endptr;
	int ret;

	if (!spi_is_ready_dt(&bus)) {
		shell_print(sh, "spi bus not ready");
		return -ENODEV;
	}
	if (argc > 1) {
		len = strtoul(argv[1], &endptr, 0);
	}
	if (len < 4U || len > SPI_TX_TEST_MAX) {
		shell_error(sh, "length must be 4..%u", SPI_TX_TEST_MAX);
		return -EINVAL;
	}

	/* 0x03 read from 0x100000, full-duplex with equal TX/RX length. */
	tx_data[0] = 0x03U;
	tx_data[1] = 0x10U;
	tx_data[2] = 0x00U;
	tx_data[3] = 0x00U;
	memset(&tx_data[4], 0xff, len - 4U);
	memset(rx_data, 0, len);

	tx_buf.buf = tx_data;
	tx_buf.len = len;
	rx_buf.buf = rx_data;
	rx_buf.len = len;
	config.frequency = 50000000U;

	ret = spi_transceive(bus.bus, &config, &tx, &rx);
	shell_print(sh,
		    "SPI duplex test: len=%lu ret=%d rx[4..11]=%02x %02x %02x %02x %02x %02x %02x "
		    "%02x crc=%08x",
		    len, ret, rx_data[4], rx_data[5], rx_data[6], rx_data[7], rx_data[8],
		    rx_data[9], rx_data[10], rx_data[11],
		    crc32_ieee(&rx_data[4], (size_t)len - 4U));

	return ret;
}

SHELL_CMD_REGISTER(spi_id, NULL, "Read SPI NOR JEDEC ID at 50 MHz", cmd_spi_id);
SHELL_CMD_REGISTER(spi_id_slow, NULL, "Read SPI NOR JEDEC ID at 1 MHz", cmd_spi_id_slow);
SHELL_CMD_ARG_REGISTER(spi_tx_test, NULL, "TX-only SPI transfer test: spi_tx_test [dummy_bytes]",
		       cmd_spi_tx_test, 1, 1);
SHELL_CMD_ARG_REGISTER(spi_duplex_test, NULL, "Full-duplex SPI DMA test: spi_duplex_test [length]",
		       cmd_spi_duplex_test, 1, 1);
