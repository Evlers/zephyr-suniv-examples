/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: USB device Mass Storage.
 *
 * The controller can only run in one role, so device mode is a build-time
 * choice (usb_device.conf + boards/usb_device.overlay).  One LUN exports the
 * active medium via the Disk Access proxy in reel_usb_storage.c.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/usb/class/usbd_msc.h>
#include <zephyr/usb/usb_ch9.h>
#include <zephyr/usb/usbd.h>

#include "reel_internal.h"

USBD_DEVICE_DEFINE(reel_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), 0x2fe3,
		   0x0002);
USBD_DESC_LANG_DEFINE(reel_lang);
USBD_DESC_MANUFACTURER_DEFINE(reel_mfr, "Evlers");
USBD_DESC_PRODUCT_DEFINE(reel_product, "Evlers Reel Storage");
USBD_DESC_CONFIG_DEFINE(fs_cfg_desc, "Full Speed");
USBD_DESC_CONFIG_DEFINE(hs_cfg_desc, "High Speed");
USBD_CONFIGURATION_DEFINE(reel_fs_config, 0, 100, &fs_cfg_desc);
USBD_CONFIGURATION_DEFINE(reel_hs_config, 0, 100, &hs_cfg_desc);

USBD_DEFINE_MSC_LUN(reel_storage, REEL_USB_STORAGE_DISK, "Evlers",
		    "Reel Storage", "1.00");

static atomic_t configured;
static atomic_t enabled;
K_MUTEX_DEFINE(usb_connection_lock);

bool reel_usb_device_enabled(void)
{
	return atomic_get(&enabled) != 0;
}

bool reel_usb_device_enumerated(void)
{
	return atomic_get(&configured) != 0;
}

static void usb_msg_cb(struct usbd_context *ctx, const struct usbd_msg *msg)
{
	ARG_UNUSED(ctx);

	if (msg->type == USBD_MSG_CONFIGURATION) {
		bool attached = msg->status != 0 && reel_usb_device_enabled();

		atomic_set(&configured, attached);
		reel_usb_storage_host_attached(attached);
	} else if (msg->type == USBD_MSG_RESET ||
		   msg->type == USBD_MSG_VBUS_REMOVED) {
		atomic_clear(&configured);
		reel_usb_storage_host_attached(false);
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

		/* The MSC function has a single interface: no IAD triple. */
		ret = usbd_device_set_code_triple(&reel_usbd, USBD_SPEED_HS, 0, 0,
						  0);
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

	ret = usbd_device_set_code_triple(&reel_usbd, USBD_SPEED_FS, 0, 0, 0);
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

	return reel_usb_device_set_enabled(true);
}

int reel_usb_device_start(void)
{
	int ret;

	ret = reel_usb_storage_init();
	if (ret != 0) {
		return ret;
	}

	return usb_device_init();
}

int reel_usb_device_set_enabled(bool enable)
{
	int ret = 0;

	k_mutex_lock(&usb_connection_lock, K_FOREVER);
	if (enable != reel_usb_device_enabled()) {
		atomic_set(&enabled, enable);
		ret = enable ? usbd_enable(&reel_usbd) : usbd_disable(&reel_usbd);
		if (ret != 0) {
			atomic_set(&enabled, !enable);
		} else if (!enable) {
			atomic_clear(&configured);
			reel_usb_storage_host_attached(false);
		}
	}
	k_mutex_unlock(&usb_connection_lock);

	return ret;
}
