/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MangoPi R3 USB OTG CDC ACM echo.
 *
 * The device enumerates as a CDC ACM serial port on the micro-USB connector
 * J2 (SoC USB_DP/USB_DM). Opening the port asserts DTR, at which point the
 * sample sends a banner and echoes every byte received from the host back to
 * it. This exercises enumeration, the control endpoint, bulk IN and bulk OUT.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/usb/usb_ch9.h>
#include <zephyr/usb/usbd.h>

#include <errno.h>
#include <string.h>

#include "app_watchdog.h"

LOG_MODULE_REGISTER(usb_cdc_acm_sample, LOG_LEVEL_INF);

#define SAMPLE_VID		0x2fe3
#define SAMPLE_PID		0x0001
#define RING_BUF_SIZE		1024
#define XFER_CHUNK_SIZE		64
#define LOG_INTERVAL_BYTES	1024

static const struct device *const cdc_uart =
	DEVICE_DT_GET(DT_NODELABEL(cdc_acm_uart0));

USBD_DEVICE_DEFINE(sample_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
		   SAMPLE_VID, SAMPLE_PID);

USBD_DESC_LANG_DEFINE(sample_lang);
USBD_DESC_MANUFACTURER_DEFINE(sample_mfr, "MangoPi");
USBD_DESC_PRODUCT_DEFINE(sample_product, "MangoPi R3 CDC ACM");
USBD_DESC_CONFIG_DEFINE(fs_cfg_desc, "FS Configuration");
USBD_DESC_CONFIG_DEFINE(hs_cfg_desc, "HS Configuration");
USBD_CONFIGURATION_DEFINE(sample_fs_config, 0, 100, &fs_cfg_desc);
USBD_CONFIGURATION_DEFINE(sample_hs_config, 0, 100, &hs_cfg_desc);

K_SEM_DEFINE(dtr_sem, 0, 1);

static uint8_t rx_ring_data[RING_BUF_SIZE];
static struct ring_buf rx_ring;
static bool rx_throttled;
static uint32_t rx_bytes;
static uint32_t echo_bytes;
static uint32_t next_log;

static const char banner[] = "\r\nMangoPi R3 USB CDC ACM ready\r\n";

static void usb_msg_cb(struct usbd_context *const ctx, const struct usbd_msg *msg)
{
	ARG_UNUSED(ctx);

	switch (msg->type) {
	case USBD_MSG_CDC_ACM_CONTROL_LINE_STATE: {
		uint32_t dtr = 0U;

		if (uart_line_ctrl_get(msg->dev, UART_LINE_CTRL_DTR, &dtr) == 0 &&
		    dtr != 0U) {
			k_sem_give(&dtr_sem);
		}
		break;
	}
	case USBD_MSG_CDC_ACM_LINE_CODING: {
		uint32_t baudrate = 0U;

		if (uart_line_ctrl_get(msg->dev, UART_LINE_CTRL_BAUD_RATE,
				       &baudrate) == 0) {
			LOG_INF("Host baudrate %u", baudrate);
		}
		break;
	}
	default:
		LOG_DBG("USBD message: %s", usbd_msg_type_string(msg->type));
		break;
	}
}

static int usb_device_init(void)
{
	int ret;

	ret = usbd_add_descriptor(&sample_usbd, &sample_lang);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&sample_usbd, &sample_mfr);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&sample_usbd, &sample_product);
	if (ret != 0) {
		return ret;
	}

	if (USBD_SUPPORTS_HIGH_SPEED &&
	    usbd_caps_speed(&sample_usbd) == USBD_SPEED_HS) {
		ret = usbd_add_configuration(&sample_usbd, USBD_SPEED_HS,
					     &sample_hs_config);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_register_all_classes(&sample_usbd, USBD_SPEED_HS, 1,
						NULL);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_device_set_code_triple(&sample_usbd, USBD_SPEED_HS,
						  0xef, 0x02, 0x01);
		if (ret != 0) {
			return ret;
		}
	}

	ret = usbd_add_configuration(&sample_usbd, USBD_SPEED_FS,
				     &sample_fs_config);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_register_all_classes(&sample_usbd, USBD_SPEED_FS, 1, NULL);
	if (ret != 0) {
		return ret;
	}

	/*
	 * The CDC ACM function has two interfaces; use the Interface
	 * Association Descriptor code triple.
	 */
	ret = usbd_device_set_code_triple(&sample_usbd, USBD_SPEED_FS,
					  0xef, 0x02, 0x01);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_msg_register_cb(&sample_usbd, usb_msg_cb);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_init(&sample_usbd);
	if (ret != 0) {
		return ret;
	}

	return usbd_enable(&sample_usbd);
}

static void cdc_uart_isr(const struct device *dev, void *user_data)
{
	uint8_t buf[XFER_CHUNK_SIZE];

	ARG_UNUSED(user_data);

	while (true) {
		int space;
		int recv_len;
		int rb_len;
		int send_len;

		uart_irq_update(dev);

		if (uart_irq_is_pending(dev) <= 0) {
			break;
		}

		if (!rx_throttled && uart_irq_rx_ready(dev)) {
			size_t room = ring_buf_space_get(&rx_ring);
			size_t len = MIN(room, sizeof(buf));

			if (len == 0U) {
				uart_irq_rx_disable(dev);
				rx_throttled = true;
				continue;
			}

			recv_len = uart_fifo_read(dev, buf, len);
			if (recv_len < 0) {
				LOG_ERR("CDC ACM FIFO read failed: %d", recv_len);
				recv_len = 0;
			}

			rb_len = ring_buf_put(&rx_ring, buf, recv_len);
			rx_bytes += rb_len;
			if (rb_len < recv_len) {
				LOG_ERR("Ring buffer drop %d bytes",
					recv_len - rb_len);
			}

			if (rb_len > 0) {
				uart_irq_tx_enable(dev);
			}
		}

		space = uart_irq_tx_ready(dev);
		if (space > 0) {
			size_t len = MIN((size_t)space, sizeof(buf));

			rb_len = ring_buf_get(&rx_ring, buf, len);
			if (rb_len == 0) {
				uart_irq_tx_disable(dev);
				continue;
			}

			if (rx_throttled) {
				uart_irq_rx_enable(dev);
				rx_throttled = false;
			}

			send_len = uart_fifo_fill(dev, buf, rb_len);
			echo_bytes += send_len;
			if (send_len < rb_len) {
				LOG_ERR("CDC ACM FIFO drop %d bytes",
					rb_len - send_len);
			}

			if (rx_bytes >= next_log) {
				next_log = rx_bytes + LOG_INTERVAL_BYTES;
				LOG_INF("RX %u bytes, echoed %u bytes", rx_bytes,
					echo_bytes);
			}
		}
	}
}

int main(void)
{
	int ret;

	if (!device_is_ready(cdc_uart)) {
		LOG_ERR("CDC ACM UART not ready");
		return 0;
	}

	ret = usb_device_init();
	if (ret != 0) {
		LOG_ERR("USB device initialization failed: %d", ret);
		return 0;
	}

	ring_buf_init(&rx_ring, sizeof(rx_ring_data), rx_ring_data);

	LOG_INF("USB CDC ACM enabled, waiting for DTR");

	/* Waiting for the host to open the port is normal idle time. */
	do {
		app_watchdog_ping();
		ret = k_sem_take(&dtr_sem, K_SECONDS(1));
	} while (ret == -EAGAIN);
	if (ret != 0) {
		LOG_ERR("DTR wait failed: %d", ret);
		return 0;
	}

	LOG_INF("DTR asserted, starting echo");
	next_log = LOG_INTERVAL_BYTES;

	(void)uart_line_ctrl_set(cdc_uart, UART_LINE_CTRL_DCD, 1);
	(void)uart_line_ctrl_set(cdc_uart, UART_LINE_CTRL_DSR, 1);

	/* Give the host time to finish line settings before the first data. */
	k_msleep(100);

	uart_irq_callback_set(cdc_uart, cdc_uart_isr);

	/* Queue the banner before the interrupt handlers can touch the ring. */
	(void)ring_buf_put(&rx_ring, banner, sizeof(banner) - 1U);

	uart_irq_rx_enable(cdc_uart);
	uart_irq_tx_enable(cdc_uart);

	app_watchdog_run();
	return 0;
}
