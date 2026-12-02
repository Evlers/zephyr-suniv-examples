/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * TWI0 interrupt-engine and asynchronous API regression commands.
 *
 * Every transfer uses the NS2009 at 0x48. The ADC commands are read-only and
 * have no persistent side effects. Long transfers are reads, which are safe
 * even when the returned bytes are not meaningful.
 */

#include <errno.h>
#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/time_units.h>
#include <zephyr/sys/util.h>

#include "i2c_test.h"

#define TWI_CTL_OFFSET  0x0cU
#define TWI_LCR_OFFSET  0x20U
#define TWI_LCR_SCL_EN  BIT(2)

#define ASYNC_BUF_SIZE  256U
#define ASYNC_DEFAULT_LEN 128U

static const struct device *const i2c0 = DEVICE_DT_GET(DT_NODELABEL(i2c0));

static uint8_t async_command;
static uint8_t async_buf[ASYNC_BUF_SIZE];
static struct i2c_msg async_msgs[2];

static uint8_t busy_command;
static uint8_t busy_buf[2];
static struct i2c_msg busy_msgs[2];

static uint8_t nack_command;
static uint8_t nack_buf[2];
static struct i2c_msg nack_msgs[2];

static struct k_sem async_done;
static atomic_t async_callback_count;
static atomic_t async_result;
static volatile uint32_t async_done_cycles;

static atomic_t worker_ticks;
static bool worker_started;
static K_THREAD_STACK_DEFINE(worker_stack, 1024);
static struct k_thread worker_thread;

static void async_callback(const struct device *dev, int result, void *userdata)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(userdata);

	async_done_cycles = k_cycle_get_32();
	atomic_inc(&async_callback_count);
	atomic_set(&async_result, result);
	k_sem_give(&async_done);
}

static void worker_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (true) {
		atomic_inc(&worker_ticks);
		k_msleep(1);
	}
}

static void ensure_worker(void)
{
	if (!worker_started) {
		k_thread_create(&worker_thread, worker_stack,
				K_THREAD_STACK_SIZEOF(worker_stack),
				worker_entry, NULL, NULL, NULL,
				K_PRIO_PREEMPT(10), 0, K_NO_WAIT);
		k_thread_name_set(&worker_thread, "i2c_worker");
		worker_started = true;
	}
}

static int submit_async_read(uint32_t length, i2c_callback_t callback,
			     void *userdata)
{
	if (length == 0U || length > ASYNC_BUF_SIZE) {
		return -EINVAL;
	}

	async_command = NS2009_CMD_X;
	async_msgs[0] = (struct i2c_msg){
		.buf = &async_command,
		.len = 1U,
		.flags = I2C_MSG_WRITE,
	};
	async_msgs[1] = (struct i2c_msg){
		.buf = async_buf,
		.len = length,
		.flags = I2C_MSG_READ | I2C_MSG_RESTART,
	};

	return i2c_transfer_cb(i2c0, async_msgs, 2U, NS2009_ADDR, callback,
			       userdata);
}

static void reset_async_state(void)
{
	k_sem_reset(&async_done);
	atomic_clear(&async_callback_count);
	atomic_clear(&async_result);
	async_done_cycles = 0U;
}

static int async_wait(const struct shell *sh, uint32_t timeout_ms,
		      uint32_t *done_cycles, uint32_t *ticks_at_done)
{
	int ret = k_sem_take(&async_done, K_MSEC(timeout_ms));
	uint32_t callbacks;

	if (done_cycles != NULL) {
		*done_cycles = async_done_cycles;
	}
	if (ticks_at_done != NULL) {
		*ticks_at_done = atomic_get(&worker_ticks);
	}

	k_msleep(20);
	callbacks = atomic_get(&async_callback_count);

	shell_print(sh, "async wait=%d callbacks=%u result=%d",
		    ret, callbacks, (int)atomic_get(&async_result));

	return (ret == 0 && callbacks == 1U) ? 0 : -EIO;
}

static int cmd_async(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t length = ASYNC_DEFAULT_LEN;
	uint32_t cycle_start;
	uint32_t cycle_end;
	uint32_t done_cycles;
	uint32_t ticks_before;
	uint32_t ticks_at_done;
	uint32_t transfer_us;
	int ret;

	if (argc > 1) {
		length = (uint32_t)strtoul(argv[1], NULL, 0);
	}
	if (length < 2U || length > ASYNC_BUF_SIZE) {
		shell_error(sh, "length must be 2..%u", ASYNC_BUF_SIZE);
		return -EINVAL;
	}
	if (!device_is_ready(i2c0)) {
		shell_error(sh, "i2c0 is not ready");
		return -ENODEV;
	}

	reset_async_state();
	ensure_worker();
	ticks_before = atomic_get(&worker_ticks);

	cycle_start = k_cycle_get_32();
	ret = submit_async_read(length, async_callback, NULL);
	cycle_end = k_cycle_get_32();

	shell_print(sh, "submit ret=%d latency=%u us len=%u",
		    ret, k_cyc_to_us_floor32(cycle_end - cycle_start), length);
	if (ret != 0) {
		return ret;
	}

	ret = async_wait(sh, 1000U, &done_cycles, &ticks_at_done);
	transfer_us = k_cyc_to_us_floor32(done_cycles - cycle_start);
	shell_print(sh, "transfer=%u us worker ticks before=%u at done=%u",
		    transfer_us, ticks_before, ticks_at_done);

	if (ticks_at_done == ticks_before) {
		shell_error(sh, "worker thread did not run during the transfer");
		ret = -EIO;
	}

	return ret;
}

static int cmd_async_busy(const struct shell *sh, size_t argc, char **argv)
{
	int submit_ret;
	int during_configure_ret;
	int configure_ret;
	int recover_ret;
	int second_ret;
	int wait_ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!device_is_ready(i2c0)) {
		shell_error(sh, "i2c0 is not ready");
		return -ENODEV;
	}

	reset_async_state();
	submit_ret = submit_async_read(ASYNC_BUF_SIZE, async_callback, NULL);
	shell_print(sh, "busy async submit -> %d", submit_ret);
	if (submit_ret != 0) {
		return submit_ret;
	}

	during_configure_ret = i2c_configure(i2c0,
					     I2C_SPEED_SET(I2C_SPEED_FAST) |
					     I2C_MODE_CONTROLLER);
	recover_ret = i2c_recover_bus(i2c0);

	busy_command = NS2009_CMD_X;
	busy_msgs[0] = (struct i2c_msg){
		.buf = &busy_command,
		.len = 1U,
		.flags = I2C_MSG_WRITE,
	};
	busy_msgs[1] = (struct i2c_msg){
		.buf = busy_buf,
		.len = sizeof(busy_buf),
		.flags = I2C_MSG_READ | I2C_MSG_RESTART,
	};
	second_ret = i2c_transfer_cb(i2c0, busy_msgs, 2U, NS2009_ADDR,
				     async_callback, NULL);

	shell_print(sh, "during transfer: configure=%d recover=%d second=%d",
		    during_configure_ret, recover_ret, second_ret);

	wait_ret = async_wait(sh, 2000U, NULL, NULL);
	configure_ret = i2c_configure(i2c0,
				      I2C_SPEED_SET(I2C_SPEED_STANDARD) |
				      I2C_MODE_CONTROLLER);
	shell_print(sh, "after transfer: configure=%d", configure_ret);

	return (during_configure_ret == -EBUSY && configure_ret == 0 &&
		recover_ret == -EBUSY && second_ret == -EWOULDBLOCK &&
		wait_ret == 0) ? 0 : -EIO;
}

static int cmd_async_nack(const struct shell *sh, size_t argc, char **argv)
{
	int submit_ret;
	int wait_ret;
	int recover_ret;
	int after_ret;
	uint16_t value = 0U;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	reset_async_state();
	nack_command = NS2009_CMD_X;
	nack_msgs[0] = (struct i2c_msg){
		.buf = &nack_command,
		.len = 1U,
		.flags = I2C_MSG_WRITE,
	};
	nack_msgs[1] = (struct i2c_msg){
		.buf = nack_buf,
		.len = sizeof(nack_buf),
		.flags = I2C_MSG_READ | I2C_MSG_RESTART,
	};

	submit_ret = i2c_transfer_cb(i2c0, nack_msgs, 2U, 0x7fU,
				     async_callback, NULL);
	shell_print(sh, "async NACK submit -> %d", submit_ret);
	if (submit_ret != 0) {
		return submit_ret;
	}

	wait_ret = async_wait(sh, 1000U, NULL, NULL);
	recover_ret = i2c_recover_bus(i2c0);
	after_ret = ns2009_read(NS2009_CMD_X, &value);
	shell_print(sh, "recover -> %d, next read -> %d X=%u",
		    recover_ret, after_ret, value);

	return (wait_ret == 0 && (int)atomic_get(&async_result) == -EIO &&
		recover_ret == 0 && after_ret == 0) ? 0 : -EIO;
}

static int cmd_long_read(const struct shell *sh, size_t argc, char **argv)
{
	static uint8_t command = NS2009_CMD_X;
	static uint8_t buffer[ASYNC_BUF_SIZE];
	uint32_t length = ASYNC_DEFAULT_LEN;
	struct i2c_msg msgs[2];
	int ret;

	if (argc > 1) {
		length = (uint32_t)strtoul(argv[1], NULL, 0);
	}
	if (length == 0U || length > sizeof(buffer)) {
		shell_error(sh, "length must be 1..%u", sizeof(buffer));
		return -EINVAL;
	}

	msgs[0] = (struct i2c_msg){
		.buf = &command,
		.len = 1U,
		.flags = I2C_MSG_WRITE,
	};
	msgs[1] = (struct i2c_msg){
		.buf = buffer,
		.len = length,
		.flags = I2C_MSG_READ | I2C_MSG_RESTART,
	};

	ret = i2c_transfer(i2c0, msgs, 2U, NS2009_ADDR);
	shell_print(sh, "sync long read len=%u -> %d first=%02x %02x %02x %02x",
		    length, ret, buffer[0], buffer[1], buffer[2], buffer[3]);

	return ret;
}

static int cmd_multi(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t command = NS2009_CMD_X;
	uint8_t first[2];
	uint8_t second[2];
	struct i2c_msg msgs[3] = {
		{ .buf = &command, .len = 1U, .flags = I2C_MSG_WRITE },
		{ .buf = first, .len = sizeof(first),
		  .flags = I2C_MSG_READ | I2C_MSG_RESTART },
		{ .buf = second, .len = sizeof(second),
		  .flags = I2C_MSG_READ | I2C_MSG_RESTART | I2C_MSG_STOP },
	};
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = i2c_transfer(i2c0, msgs, 3U, NS2009_ADDR);
	shell_print(sh, "multi-message -> %d read0=%02x%02x read1=%02x%02x",
		    ret, first[0], first[1], second[0], second[1]);
	return ret;
}

static int cmd_rates(const struct shell *sh, size_t argc, char **argv)
{
	uint16_t value = 0U;
	int ret;
	int restore_ret;
	int last_ret = 0;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = i2c_configure(i2c0, I2C_SPEED_SET(I2C_SPEED_FAST) |
			    I2C_MODE_CONTROLLER);
	shell_print(sh, "configure 400 kHz -> %d", ret);

	for (uint32_t i = 0U; i < 5U; i++) {
		last_ret = ns2009_read(NS2009_CMD_X, &value);
		shell_print(sh, "  400 kHz read %u: ret=%d X=%u",
			    i + 1U, last_ret, value);
		if (last_ret != 0) {
			break;
		}
	}

	restore_ret = i2c_configure(i2c0,
				    I2C_SPEED_SET(I2C_SPEED_STANDARD) |
				    I2C_MODE_CONTROLLER);
	shell_print(sh, "restore 100 kHz -> %d", restore_ret);

	return (ret == 0 && last_ret == 0 && restore_ret == 0) ? 0 : -EIO;
}

static void force_scl_low(void)
{
	sys_write32(0U, DT_REG_ADDR(DT_NODELABEL(i2c0)) + TWI_CTL_OFFSET);
	sys_write32(TWI_LCR_SCL_EN,
		    DT_REG_ADDR(DT_NODELABEL(i2c0)) + TWI_LCR_OFFSET);
}

static int cmd_stall(const struct shell *sh, size_t argc, char **argv)
{
	uint16_t value = 0U;
	int ret;
	int recover_ret;
	int after_ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	force_scl_low();
	k_busy_wait(1000);

	ret = ns2009_read(NS2009_CMD_X, &value);
	shell_print(sh, "stalled sync read -> %d (expect -116)", ret);

	recover_ret = i2c_recover_bus(i2c0);
	after_ret = ns2009_read(NS2009_CMD_X, &value);
	shell_print(sh, "recover -> %d, next read -> %d X=%u",
		    recover_ret, after_ret, value);

	return (ret == -ETIMEDOUT && recover_ret == 0 && after_ret == 0) ?
	       0 : -EIO;
}

static int cmd_async_stall(const struct shell *sh, size_t argc, char **argv)
{
	int ret;
	int recover_ret;
	int after_ret;
	uint16_t value = 0U;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	reset_async_state();
	force_scl_low();
	k_busy_wait(1000);

	ret = submit_async_read(2U, async_callback, NULL);
	shell_print(sh, "stalled async submit -> %d", ret);
	if (ret != 0) {
		return ret;
	}

	ret = async_wait(sh, 2000U, NULL, NULL);
	recover_ret = i2c_recover_bus(i2c0);
	after_ret = ns2009_read(NS2009_CMD_X, &value);
	shell_print(sh, "recover -> %d, next read -> %d X=%u",
		    recover_ret, after_ret, value);

	return (ret == 0 && (int)atomic_get(&async_result) == -ETIMEDOUT &&
		recover_ret == 0 && after_ret == 0) ? 0 : -EIO;
}

static int cmd_stats(const struct shell *sh, size_t argc, char **argv)
{
	uint16_t value;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = ns2009_read(NS2009_CMD_X, &value);
	shell_print(sh, "stats sample read -> %d X=%u", ret, value);
	shell_print(sh, "run `stats list` to inspect transfer_call_count, "
		    "message_count, bytes_read and bytes_written");

	return ret;
}

int irq_test_init(void)
{
	if (!device_is_ready(i2c0)) {
		printk("i2c0 is not ready for IRQ tests\n");
		return -ENODEV;
	}

	k_sem_init(&async_done, 0U, 1U);
	return 0;
}

SHELL_CMD_ARG_REGISTER(i2c_async, NULL,
		       "Async NS2009 read: i2c_async [len]",
		       cmd_async, 1, 1);
SHELL_CMD_ARG_REGISTER(i2c_async_busy, NULL,
		       "Async transfer with concurrent configure/recover",
		       cmd_async_busy, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_async_nack, NULL,
		       "Async NACK callback and recovery at 0x7f",
		       cmd_async_nack, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_long_read, NULL,
		       "Sync long read: i2c_long_read [len]",
		       cmd_long_read, 1, 1);
SHELL_CMD_ARG_REGISTER(i2c_multi, NULL,
		       "Three-message repeated-START transfer",
		       cmd_multi, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_rates, NULL,
		       "400 kHz read regression then restore 100 kHz",
		       cmd_rates, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_stall, NULL,
		       "Force SCL low and test sync timeout recovery",
		       cmd_stall, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_async_stall, NULL,
		       "Force SCL low and test async timeout recovery",
		       cmd_async_stall, 1, 0);
SHELL_CMD_ARG_REGISTER(i2c_stats, NULL,
		       "Run a sync read for I2C_STATS",
		       cmd_stats, 1, 0);
