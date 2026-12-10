/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: USB CDC ACM echo.
 */

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/usb/usb_ch9.h>
#include <zephyr/usb/usbd.h>

#define BUFFER_SIZE 1024
#define CDC_NODE DT_NODELABEL(cdc_acm_uart0)

static const struct device *const cdc_uart = DEVICE_DT_GET(CDC_NODE);
USBD_DEVICE_DEFINE(reel_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), 0x2fe3, 0x0001);
USBD_DESC_LANG_DEFINE(reel_lang);
USBD_DESC_MANUFACTURER_DEFINE(reel_mfr, "Evlers");
USBD_DESC_PRODUCT_DEFINE(reel_product, "Evlers Reel USB Diagnostics");
USBD_DESC_CONFIG_DEFINE(fs_cfg_desc, "Full Speed");
USBD_DESC_CONFIG_DEFINE(hs_cfg_desc, "High Speed");
USBD_CONFIGURATION_DEFINE(reel_fs_config, 0, 100, &fs_cfg_desc);
USBD_CONFIGURATION_DEFINE(reel_hs_config, 0, 100, &hs_cfg_desc);
RING_BUF_DECLARE(echo_buf, BUFFER_SIZE);
static bool rx_paused;
static atomic_t configured;
static atomic_t echoed;

void reel_usb_device_state(bool *enumerated, uint32_t *echo_bytes)
{
	*enumerated = atomic_get(&configured);
	*echo_bytes = (uint32_t)atomic_get(&echoed);
}

static void usb_msg_cb(struct usbd_context *ctx, const struct usbd_msg *msg)
{
	ARG_UNUSED(ctx);
	if (msg->type == USBD_MSG_CONFIGURATION) {
		atomic_set(&configured, msg->status != 0);
	} else if (msg->type == USBD_MSG_RESET || msg->type == USBD_MSG_VBUS_REMOVED) {
		atomic_clear(&configured);
		atomic_clear(&echoed);
	}
}

static int usb_device_init(void)
{
	int ret;

	ret = usbd_add_descriptor(&reel_usbd, &reel_lang);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&reel_usbd, &reel_mfr);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&reel_usbd, &reel_product);
	if (ret != 0) {
		return ret;
	}

	if (USBD_SUPPORTS_HIGH_SPEED &&
	    usbd_caps_speed(&reel_usbd) == USBD_SPEED_HS) {
		ret = usbd_add_configuration(&reel_usbd, USBD_SPEED_HS,
					     &reel_hs_config);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_register_all_classes(&reel_usbd, USBD_SPEED_HS, 1,
						NULL);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_device_set_code_triple(&reel_usbd, USBD_SPEED_HS,
						  0xef, 0x02, 0x01);
		if (ret != 0) {
			return ret;
		}
	}

	ret = usbd_add_configuration(&reel_usbd, USBD_SPEED_FS,
				     &reel_fs_config);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_register_all_classes(&reel_usbd, USBD_SPEED_FS, 1, NULL);
	if (ret != 0) {
		return ret;
	}

	/*
	 * The CDC ACM function has two interfaces; use the Interface
	 * Association Descriptor code triple.
	 */
	ret = usbd_device_set_code_triple(&reel_usbd, USBD_SPEED_FS,
					  0xef, 0x02, 0x01);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_msg_register_cb(&reel_usbd, usb_msg_cb);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_init(&reel_usbd);
	if (ret != 0) {
		return ret;
	}

	return usbd_enable(&reel_usbd);
}

static void cdc_uart_isr(const struct device *dev, void *data)
{
	uint8_t *bytes;

	ARG_UNUSED(data);
	uart_irq_update(dev);
	if (!rx_paused && uart_irq_rx_ready(dev)) {
		uint32_t len = MIN(ring_buf_put_ptr(&echo_buf, &bytes, 0), 64U);

		if (len) {
			int read = uart_fifo_read(dev, bytes, len);

			ring_buf_commit(&echo_buf, read > 0 ? (size_t)read : 0U);
			if (read > 0) {
				uart_irq_tx_enable(dev);
			}
		} else {
			uart_irq_rx_disable(dev);
			rx_paused = true;
		}
	}
	int available = uart_irq_tx_ready(dev);

	if (available > 0) {
		uint32_t len = MIN(ring_buf_get_ptr(&echo_buf, &bytes, 0), (uint32_t)available);

		if (len) {
			int sent = uart_fifo_fill(dev, bytes, len);

			ring_buf_consume(&echo_buf, sent > 0 ? (size_t)sent : 0U);
			if (sent > 0) {
				atomic_add(&echoed, sent);
				if (rx_paused) {
					rx_paused = false;
					uart_irq_rx_enable(dev);
				}
			}
		}
		if (ring_buf_is_empty(&echo_buf)) {
			uart_irq_tx_disable(dev);
		}
	}
}

int reel_usb_device_start(void)
{
	if (!device_is_ready(cdc_uart)) {
		return -ENODEV;
	}
	int ret = uart_irq_callback_user_data_set(cdc_uart, cdc_uart_isr, NULL);

	if (!ret) {
		ret = usb_device_init();
	}
	if (!ret) {
		uart_irq_rx_enable(cdc_uart);
	}
	return ret;
}
