/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * USB host and OTG boost support for the video application.
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/regulator.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#if defined(CONFIG_UHC_MUSB_SUNIV)
#include <zephyr/usb/class/usbh_msc.h>
#include <zephyr/usb/usbh.h>
#endif

#include "ve_usb.h"

#if defined(CONFIG_UHC_MUSB_SUNIV)
#define VE_HAS_USB_HOST 1
static const struct device *const uhc_dev =
	DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0));
USBH_CONTROLLER_DEFINE(ve_host, DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0)));
/* Result of usbh_init()/usbh_enable(); -EAGAIN until ve_usb_init() runs. */
static int usb_host_result = -EAGAIN;
#else
#define VE_HAS_USB_HOST 0
#endif

#if defined(CONFIG_REGULATOR_BQ24259) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(bq24259_otg), okay)
#define VE_HAS_OTG_BOOST 1
static const struct device *const otg_boost =
	DEVICE_DT_GET(DT_NODELABEL(bq24259_otg));
#else
#define VE_HAS_OTG_BOOST 0
#endif

#if VE_HAS_OTG_BOOST
static void otg_boost_work_handler(struct k_work *work);

static K_WORK_DELAYABLE_DEFINE(otg_boost_work, otg_boost_work_handler);

static void otg_boost_work_handler(struct k_work *work)
{
	int ret;

	ARG_UNUSED(work);

	ret = regulator_enable(otg_boost);
	if (ret == 0 || ret == -EALREADY) {
		printk("ve: USB OTG boost on\n");
		return;
	}
	if (ret == -EBUSY) {
		printk("ve: USB OTG boost waits for external VBUS\n");
		(void)k_work_reschedule(&otg_boost_work, K_MSEC(1000));
		return;
	}
	printk("ve: USB OTG boost failed (%d)\n", ret);
}
#endif

void ve_usb_init(void)
{
#if VE_HAS_USB_HOST
	int ret;

#if VE_HAS_OTG_BOOST
	(void)k_work_reschedule(&otg_boost_work, K_NO_WAIT);
#endif
	ret = usbh_init(&ve_host);
	if (ret == 0) {
		ret = usbh_enable(&ve_host);
	}
	usb_host_result = ret;
	if (ret != 0) {
		printk("ve: USB host init failed: %d\n", ret);
#if VE_HAS_OTG_BOOST
		(void)k_work_cancel_delayable(&otg_boost_work);
		(void)regulator_disable(otg_boost);
#endif
		return;
	}
	printk("ve: USB host enabled\n");
#endif
}

int ve_usb_status(const struct shell *sh)
{
#if defined(CONFIG_UHC_MUSB_SUNIV)
	shell_print(sh, "host=%s",
		    device_is_ready(uhc_dev) ? "ready" : "not ready");
	if (usb_host_result == 0) {
		shell_print(sh, "usb-stack=ready");
	} else if (usb_host_result == -EAGAIN) {
		shell_print(sh, "usb-stack=not-started");
	} else {
		shell_print(sh, "usb-stack=failed error=%d", usb_host_result);
	}
#if defined(CONFIG_USBH_MSC_CLASS)
	if (usbh_msc_ready()) {
		struct usbh_msc_info info;
		int ret = usbh_msc_get_info(&info);

		if (ret != 0) {
			shell_error(sh, "msc info failed: %d", ret);
			return ret;
		}
		shell_print(sh, "msc: %.8s %.16s %.4s %u blocks x %u bytes",
			    info.vendor, info.product, info.revision,
			    (unsigned int)info.block_count,
			    (unsigned int)info.block_size);
		return 0;
	}
	shell_print(sh, "msc: no device");
	return 0;
#else
	shell_error(sh, "USB host MSC class is not built");
	return -ENOTSUP;
#endif
#else
	shell_error(sh, "USB host not built (use usb_host.conf)");
	return -ENOTSUP;
#endif
}
