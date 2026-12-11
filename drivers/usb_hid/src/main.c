/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MangoPi R3 USB OTG vendor-defined HID example.
 *
 * The device enumerates as a non-boot HID device with one vendor-defined
 * top-level collection and three 64-byte reports:
 *
 *   - input report   (report ID 0, 64 bytes) over interrupt IN
 *   - output report  (report ID 0, 64 bytes) over interrupt OUT
 *   - feature report (report ID 0, 64 bytes) over the control pipe
 *
 * No report IDs are used, so a host sees InputReportByteLength,
 * OutputReportByteLength and FeatureReportByteLength all equal to 64.
 *
 * Every feature/output report received from the host is echoed back as an
 * input report with the same 64 bytes. A host can therefore verify the report
 * length and data consistency in both directions without any keyboard or
 * mouse semantics:
 *
 *   SetFeature(64 bytes) -> ReadFile(input, 64 bytes) -> compare
 *   WriteFile(output, 64 bytes) -> ReadFile(input, 64 bytes) -> compare
 *   GetFeature(64 bytes) -> compare with the last feature payload
 *
 * The shell commands expose the counters and can submit an input report:
 *
 *   hid status
 *   hid send [seed]
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <zephyr/usb/class/usbd_hid.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/sys/crc.h>

#include <stdlib.h>
#include <string.h>

#include "app_watchdog.h"

LOG_MODULE_REGISTER(usb_hid_sample, LOG_LEVEL_INF);

#define SAMPLE_VID		0x2fe3
#define SAMPLE_PID		0x0003
#define REPORT_SIZE		64U

/*
 * Vendor-defined usage page 0xFF00, usage 0x01, one application collection.
 * A single report of each type; no report IDs.
 */
static const uint8_t hid_report_desc[] = {
	0x06, 0x00, 0xFF,	/* Usage Page (Vendor 0xFF00) */
	0x09, 0x01,		/* Usage (0x01) */
	0xA1, 0x01,		/* Collection (Application) */
	0x09, 0x02,		/*   Usage (0x02) */
	0x15, 0x00,		/*   Logical Minimum (0) */
	0x26, 0xFF, 0x00,	/*   Logical Maximum (255) */
	0x75, 0x08,		/*   Report Size (8) */
	0x95, 0x40,		/*   Report Count (64) */
	0x81, 0x02,		/*   Input (Data,Var,Abs) */
	0x09, 0x03,		/*   Usage (0x03) */
	0x15, 0x00,		/*   Logical Minimum (0) */
	0x26, 0xFF, 0x00,	/*   Logical Maximum (255) */
	0x75, 0x08,		/*   Report Size (8) */
	0x95, 0x40,		/*   Report Count (64) */
	0x91, 0x02,		/*   Output (Data,Var,Abs) */
	0x09, 0x04,		/*   Usage (0x04) */
	0x15, 0x00,		/*   Logical Minimum (0) */
	0x26, 0xFF, 0x00,	/*   Logical Maximum (255) */
	0x75, 0x08,		/*   Report Size (8) */
	0x95, 0x40,		/*   Report Count (64) */
	0xB1, 0x02,		/*   Feature (Data,Var,Abs) */
	0xC0,			/* End Collection */
};

USBD_DEVICE_DEFINE(hid_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
		   SAMPLE_VID, SAMPLE_PID);

USBD_DESC_LANG_DEFINE(hid_lang);
USBD_DESC_MANUFACTURER_DEFINE(hid_mfr, "MangoPi");
USBD_DESC_PRODUCT_DEFINE(hid_product, "MangoPi R3 HID Test");
USBD_DESC_CONFIG_DEFINE(hid_fs_cfg_desc, "FS Configuration");
USBD_DESC_CONFIG_DEFINE(hid_hs_cfg_desc, "HS Configuration");
USBD_CONFIGURATION_DEFINE(hid_fs_config, 0, 100, &hid_fs_cfg_desc);
USBD_CONFIGURATION_DEFINE(hid_hs_config, 0, 100, &hid_hs_cfg_desc);

static const struct device *const hid_dev =
	DEVICE_DT_GET_ONE(zephyr_hid_device);

/* The report passed to hid_device_submit_report() must be aligned. */
static uint8_t tx_report[REPORT_SIZE] __aligned(4);
static uint8_t feature_buf[REPORT_SIZE];
K_MSGQ_DEFINE(echo_q, REPORT_SIZE, 4, 4);

static volatile bool iface_ready;
static volatile uint32_t rx_reports;
static volatile uint32_t tx_reports;
static volatile uint32_t tx_errors;
static volatile uint8_t last_type;
static volatile uint32_t last_crc;

static uint8_t pattern_byte(size_t offset, unsigned int seed)
{
	return (uint8_t)((offset * 37U + seed) & 0xFFU);
}

static void enqueue_echo(const uint8_t *buf)
{
	if (k_msgq_put(&echo_q, buf, K_NO_WAIT) != 0) {
		LOG_ERR("Echo queue full, report dropped");
	}
}

static void hid_iface_ready_cb(const struct device *dev, const bool ready)
{
	ARG_UNUSED(dev);

	iface_ready = ready;
	LOG_INF("HID interface %s", ready ? "ready" : "not ready");
}

static int hid_get_report_cb(const struct device *dev, const uint8_t type,
			     const uint8_t id, const uint16_t len,
			     uint8_t *const buf)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(id);

	if (type != HID_REPORT_TYPE_FEATURE &&
	    type != HID_REPORT_TYPE_INPUT &&
	    type != HID_REPORT_TYPE_OUTPUT) {
		return -ENOTSUP;
	}

	if (len < REPORT_SIZE) {
		return -EINVAL;
	}

	memcpy(buf, feature_buf, REPORT_SIZE);
	LOG_INF("GET_REPORT type %u len %u", type, len);

	return REPORT_SIZE;
}

static int hid_verify_set_report_cb(const struct device *dev,
				    const uint8_t type, const uint8_t id,
				    const uint16_t len)
{
	ARG_UNUSED(dev);

	if (id != 0U) {
		return -ENOTSUP;
	}

	if (type != HID_REPORT_TYPE_FEATURE &&
	    type != HID_REPORT_TYPE_OUTPUT) {
		return -ENOTSUP;
	}

	if (len != REPORT_SIZE) {
		return -EINVAL;
	}

	return 0;
}

static int hid_set_report_cb(const struct device *dev, const uint8_t type,
			     const uint8_t id, const uint16_t len,
			     const uint8_t *const buf)
{
	ARG_UNUSED(dev);

	if (len != REPORT_SIZE) {
		return -EINVAL;
	}

	if (type == HID_REPORT_TYPE_FEATURE) {
		memcpy(feature_buf, buf, REPORT_SIZE);
	}

	last_type = type;
	last_crc = crc32_ieee(buf, len);
	rx_reports++;
	enqueue_echo(buf);

	LOG_INF("SET_REPORT type %u id %u len %u CRC32 %08x",
		type, id, len, last_crc);

	return 0;
}

static void hid_output_report_cb(const struct device *dev, const uint16_t len,
				 const uint8_t *const buf)
{
	ARG_UNUSED(dev);

	if (len != REPORT_SIZE) {
		LOG_WRN("Unexpected output report length %u", len);
		return;
	}

	last_type = HID_REPORT_TYPE_OUTPUT;
	last_crc = crc32_ieee(buf, len);
	rx_reports++;
	enqueue_echo(buf);

	LOG_INF("OUTPUT_REPORT len %u CRC32 %08x", len, last_crc);
}

static void hid_set_idle_cb(const struct device *dev, const uint8_t id,
			    const uint32_t duration)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(id);
	ARG_UNUSED(duration);
}

static uint32_t hid_get_idle_cb(const struct device *dev, const uint8_t id)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(id);

	return 0;
}

static void hid_set_protocol_cb(const struct device *dev, const uint8_t proto)
{
	ARG_UNUSED(dev);

	LOG_INF("HID protocol %u", proto);
}

static const struct hid_device_ops hid_ops = {
	.iface_ready = hid_iface_ready_cb,
	.get_report = hid_get_report_cb,
	.verify_set_report = hid_verify_set_report_cb,
	.set_report = hid_set_report_cb,
	.output_report = hid_output_report_cb,
	.set_idle = hid_set_idle_cb,
	.get_idle = hid_get_idle_cb,
	.set_protocol = hid_set_protocol_cb,
};

/*
 * The HID callbacks run in the USB device stack thread, where a synchronous
 * hid_device_submit_report() would block. Move the echo to its own thread.
 */
static void hid_echo_thread(void *arg1, void *arg2, void *arg3)
{
	uint8_t msg[REPORT_SIZE];

	ARG_UNUSED(arg1);
	ARG_UNUSED(arg2);
	ARG_UNUSED(arg3);

	while (true) {
		k_msgq_get(&echo_q, msg, K_FOREVER);
		memcpy(tx_report, msg, REPORT_SIZE);

		int ret = hid_device_submit_report(hid_dev, REPORT_SIZE,
						   tx_report);

		if (ret != 0) {
			tx_errors++;
			LOG_ERR("hid_device_submit_report failed: %d", ret);
		} else {
			tx_reports++;
		}
	}
}

K_THREAD_DEFINE(hid_echo_tid, 1536, hid_echo_thread, NULL, NULL, NULL,
		7, 0, 0);

static int cmd_hid_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "HID %s: iface_ready=%d rx=%u tx=%u errors=%u",
		    hid_dev->name, iface_ready, rx_reports, tx_reports,
		    tx_errors);
	shell_print(sh, "last report: type %u CRC32 %08x", last_type,
		    last_crc);

	return 0;
}

static int cmd_hid_send(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t buf[REPORT_SIZE];
	unsigned int seed = 11U;
	int ret;

	if (argc > 1) {
		seed = (unsigned int)strtoul(argv[1], NULL, 0);
	}

	for (size_t i = 0; i < REPORT_SIZE; i++) {
		buf[i] = pattern_byte(i, seed);
	}

	ret = k_msgq_put(&echo_q, buf, K_NO_WAIT);
	if (ret != 0) {
		shell_error(sh, "echo queue full");
		return ret;
	}

	shell_print(sh, "queued one input report, seed %u", seed);

	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(hid_cmds,
	SHELL_CMD(status, NULL, "Show report counters", cmd_hid_status),
	SHELL_CMD_ARG(send, NULL, "Queue one input report: send [seed]",
		      cmd_hid_send, 1, 1),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(hid, &hid_cmds, "USB HID report test commands", NULL);

static int usb_device_init(void)
{
	int ret;

	ret = usbd_add_descriptor(&hid_usbd, &hid_lang);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&hid_usbd, &hid_mfr);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_add_descriptor(&hid_usbd, &hid_product);
	if (ret != 0) {
		return ret;
	}

	if (USBD_SUPPORTS_HIGH_SPEED &&
	    usbd_caps_speed(&hid_usbd) == USBD_SPEED_HS) {
		ret = usbd_add_configuration(&hid_usbd, USBD_SPEED_HS,
					     &hid_hs_config);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_register_all_classes(&hid_usbd, USBD_SPEED_HS, 1,
						NULL);
		if (ret != 0) {
			return ret;
		}

		ret = usbd_device_set_code_triple(&hid_usbd, USBD_SPEED_HS,
						  0, 0, 0);
		if (ret != 0) {
			return ret;
		}
	}

	ret = usbd_add_configuration(&hid_usbd, USBD_SPEED_FS, &hid_fs_config);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_register_all_classes(&hid_usbd, USBD_SPEED_FS, 1, NULL);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_device_set_code_triple(&hid_usbd, USBD_SPEED_FS, 0, 0, 0);
	if (ret != 0) {
		return ret;
	}

	ret = usbd_init(&hid_usbd);
	if (ret != 0) {
		return ret;
	}

	return usbd_enable(&hid_usbd);
}

int main(void)
{
	int ret;

	if (!device_is_ready(hid_dev)) {
		LOG_ERR("HID device is not ready");
		return 0;
	}

	ret = hid_device_register(hid_dev, hid_report_desc,
				  sizeof(hid_report_desc), &hid_ops);
	if (ret != 0) {
		LOG_ERR("HID registration failed: %d", ret);
		return 0;
	}

	ret = usb_device_init();
	if (ret != 0) {
		LOG_ERR("USB device initialization failed: %d", ret);
		return 0;
	}

	LOG_INF("USB HID vendor reports enabled: 3 x %u bytes", REPORT_SIZE);


	app_watchdog_run();
	return 0;
}
