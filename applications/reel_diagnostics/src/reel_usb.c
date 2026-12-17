/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * USB backend status.  The suniv MUSB controller cannot switch between device
 * and host mode at runtime, so the role is a build-time choice (usb_device.conf
 * / usb_host.conf plus the matching overlay).  Enumeration itself needs an
 * external peer; the self-test only proves that the controller initialized.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>

#include "reel_backend.h"
#include "reel_internal.h"

#if IS_ENABLED(CONFIG_UDC_MUSB_SUNIV)
#define REEL_HAS_UDC 1
int reel_usb_device_start(void);
bool reel_usb_device_enumerated(void);
static const struct device *const udc_dev = DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0));
#else
#define REEL_HAS_UDC 0
#endif

#if IS_ENABLED(CONFIG_UHC_MUSB_SUNIV)
#define REEL_HAS_UHC 1
#include <zephyr/usb/class/usbh_msc.h>
#include <zephyr/usb/usbh.h>
static const struct device *const uhc_dev = DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0));
USBH_CONTROLLER_DEFINE(reel_host, DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0)));
#else
#define REEL_HAS_UHC 0
#endif

void reel_cap_usb_device(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "usb-device" };

#if REEL_HAS_UDC
	if (!device_is_ready(udc_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "MUSB UDC not ready";
		cap->device = udc_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = udc_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "no USB device stack in this build (use usb_device.conf)";
#endif
}

void reel_cap_usb_host(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "usb-host" };

#if REEL_HAS_UHC
	if (!device_is_ready(uhc_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "MUSB UHC not ready";
		cap->device = uhc_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = uhc_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "no USB host stack in this build (use usb_host.conf)";
#endif
}

static atomic_t stack_ready;

#if REEL_HAS_UHC
#define HOST_BOOST_RETRY_MS 1000

static bool otg_manual_off;
static void host_boost_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(host_boost_work, host_boost_work_handler);

static void host_boost_work_handler(struct k_work *work)
{
	static bool waiting_reported;
	int ret;

	ARG_UNUSED(work);

	if (otg_manual_off) {
		return;
	}

	ret = reel_charger_otg_set(true);

	if (ret == 0 || ret == -EALREADY) {
		printk("reel: USB host OTG boost on\n");
		waiting_reported = false;
		return;
	}

	/*
	 * External VBUS is present (for example the PC cable used for FEL).
	 * Keep polling so the boost starts when that supply is removed and a
	 * U disk is attached directly.
	 */
	if (ret == -EBUSY) {
		if (!waiting_reported) {
			printk("reel: USB host OTG boost waits for external VBUS\n");
			waiting_reported = true;
		}
		(void)k_work_reschedule(&host_boost_work,
					K_MSEC(HOST_BOOST_RETRY_MS));
		return;
	}

	printk("reel: USB host VBUS enable failed (%d)\n", ret);
}

static void usb_host_boost(bool enable)
{
	int ret;

	if (enable) {
		(void)k_work_reschedule(&host_boost_work, K_NO_WAIT);
		return;
	}

	(void)k_work_cancel_delayable(&host_boost_work);
	ret = reel_charger_otg_set(false);
	if (ret != 0 && ret != -EALREADY) {
		printk("reel: USB host VBUS disable failed (%d)\n", ret);
	}
}
#endif

int reel_usb_init(void)
{
#if REEL_HAS_UDC
	int ret = reel_usb_device_start();
#elif REEL_HAS_UHC
	int ret;

	/*
	 * The USB Type-C VBUS is supplied by the BQ24259 OTG boost on this
	 * board.  Keep it enabled for the whole host session; the short
	 * `reel pmic otg` test turns it back off and is not suitable here.
	 */
	usb_host_boost(true);
	ret = usbh_init(&reel_host);

	if (!ret) {
		ret = usbh_enable(&reel_host);
	}
	if (ret) {
		usb_host_boost(false);
	}
#else
	int ret = -ENOTSUP;
#endif
	atomic_set(&stack_ready, ret == 0);
	if (ret == 0) {
		printk("reel: USB %s ready\n",
		       REEL_HAS_UHC ? "Host MSC" : "Device MSC (" REEL_USB_STORAGE_DISK ")");
	} else if (ret != -ENOTSUP) {
		printk("reel: USB init failed (%d)\n", ret);
	}
	return ret;
}

int reel_usb_set_otg_power(bool enable)
{
#if REEL_HAS_UHC
	int ret;

	otg_manual_off = !enable;
	(void)k_work_cancel_delayable(&host_boost_work);
	ret = reel_charger_otg_set(enable);

	if (enable && ret == -EBUSY) {
		/*
		 * External VBUS already powers the port.  Keep the retry armed
		 * so the boost starts when that supply is removed.
		 */
		(void)k_work_reschedule(&host_boost_work, K_NO_WAIT);
		return 0;
	}

	return ret;
#else
	ARG_UNUSED(enable);
	return -ENOTSUP;
#endif
}

int reel_usb_get_info(struct reel_usb_info *out)
{
	bool otg;
	bool present;

	if (out == NULL) {
		return -EINVAL;
	}
	*out = (struct reel_usb_info){ .stack_ready = atomic_get(&stack_ready) };

	if (reel_charger_otg_get(&otg) == 0) {
		out->otg_power = otg;
		out->otg_power_valid = true;
	}
	if (reel_charger_input_present(&present) == 0) {
		out->external_vbus = present;
	}

#if REEL_HAS_UDC
	struct reel_usb_storage_info storage;

	out->mode = REEL_USB_MODE_DEVICE;
	out->controller = udc_dev->name;
	out->controller_ready = device_is_ready(udc_dev);
	out->enumerated = reel_usb_device_enumerated();
	reel_usb_storage_get_info(&storage);
	out->storage_selected = storage.selected;
	out->storage_sharing = reel_usb_device_enabled();
	out->storage_ready = storage.ready;
	out->storage_mounted = storage.mounted;
	out->storage_host = storage.host;
	out->storage_media = storage.media;
	out->storage_reason = storage.reason;
	out->capacity_bytes = storage.capacity_bytes;
	return 0;
#elif REEL_HAS_UHC
	struct usbh_msc_info disk;

	out->mode = REEL_USB_MODE_HOST;
	out->controller = uhc_dev->name;
	out->controller_ready = device_is_ready(uhc_dev);
	if (out->stack_ready && usbh_msc_get_info(&disk) == 0) {
		out->enumerated = true;
		out->capacity_bytes = (uint64_t)disk.block_count * disk.block_size;
	}
	return 0;
#else
	return -ENOTSUP;
#endif
}

#if !REEL_HAS_UDC
int reel_usb_storage_select(enum reel_usb_storage_medium medium)
{
	ARG_UNUSED(medium);
	return -ENOTSUP;
}

int reel_usb_device_set_enabled(bool enable)
{
	ARG_UNUSED(enable);
	return -ENOTSUP;
}
#endif

int reel_usb_test(void)
{
#if REEL_HAS_UHC
	struct usbh_msc_info disk;
	uint8_t block[4096] __aligned(32);
	int ret = usbh_msc_get_info(&disk);

	if (ret) {
		return ret;
	}
	if (!disk.block_size || disk.block_size > sizeof(block)) {
		return -ENOTSUP;
	}
	return usbh_msc_read_blocks_checked(disk.media_id, 0, block, sizeof(block), 1);
#elif REEL_HAS_UDC
	struct reel_usb_info info;

	reel_usb_get_info(&info);
	return info.storage_ready && info.capacity_bytes > 0U ? 0 : -ENODATA;
#else
	return -ENOTSUP;
#endif
}

int reel_quick_usb(const char **detail)
{
#if REEL_HAS_UDC
	if (!device_is_ready(udc_dev)) {
		*detail = "MUSB UDC not ready";
		return -ENODEV;
	}

	*detail = "MSC controller ready; medium state in `reel usb info`";
	return 0;
#elif REEL_HAS_UHC
	if (!device_is_ready(uhc_dev)) {
		*detail = "MUSB UHC not ready";
		return -ENODEV;
	}

	*detail = "host controller ready; enumeration requires a USB device peer";
	return 0;
#else
	*detail = "no USB stack in this build";
	return -ENOTSUP;
#endif
}
