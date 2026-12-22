/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * USB host startup and storage diagnostics shared by the media examples.
 */

#include <errno.h>
#include <string.h>

#include "media_volume_internal.h"

#define OTG_NODE DT_NODELABEL(bq24259_otg)
#define HAS_BOOST DT_NODE_HAS_STATUS(OTG_NODE, okay)

#if MEDIA_HAS_USB
#include <zephyr/device.h>
#include <zephyr/drivers/usb/uhc.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/usb/class/usbh_msc.h>
#include <zephyr/usb/usbh.h>

USBH_CONTROLLER_DEFINE(host, DEVICE_DT_GET(DT_NODELABEL(zephyr_uhc0)));

#if HAS_BOOST
#include <zephyr/drivers/mfd/bq24259.h>
#include <zephyr/drivers/regulator.h>

BUILD_ASSERT(IS_ENABLED(CONFIG_REGULATOR_BQ24259), "USB host requires the OTG regulator");

static const struct device *const boost = DEVICE_DT_GET(OTG_NODE);
static const struct device *const pmic = DEVICE_DT_GET(DT_GPARENT(OTG_NODE));
static bool boost_held;

static int boost_release(void)
{
	int ret;

	if (!boost_held) {
		return 0;
	}
	ret = regulator_disable(boost);
	if (ret == 0) {
		boost_held = false;
	}
	return ret;
}

static int boost_start(void)
{
	uint8_t status;
	uint8_t source;
	bool active;
	int ret;

	if (!device_is_ready(boost) || !device_is_ready(pmic)) {
		return -ENODEV;
	}

	ret = bq24259_reg_read(pmic, BQ24259_REG_SYSTEM_STATUS, &status);
	if (ret != 0) {
		return ret;
	}
	source = FIELD_GET(BQ24259_VBUS_STAT_MASK, status);
	if ((status & BQ24259_PG_STAT) || source == BQ24259_VBUS_HOST ||
	    source == BQ24259_VBUS_ADAPTER) {
		return -EBUSY;
	}

	ret = regulator_enable(boost);
	if (ret != 0) {
		return ret;
	}
	boost_held = true;

	/* The regulator reference alone does not confirm VBUS in OTG mode. */
	if (!WAIT_FOR((ret = bq24259_otg_is_enabled(pmic, &active)) != 0 || active,
		      250 * USEC_PER_MSEC, k_msleep(10))) {
		return -ETIMEDOUT;
	}
	return ret;
}
#endif /* HAS_BOOST */

bool media_usb_host_enabled(void)
{
	return device_is_ready(host.dev) && uhc_is_enabled(host.dev);
}

static int host_start(void)
{
	int ret;

	if (!device_is_ready(host.dev)) {
		return -ENODEV;
	}
	if (uhc_is_enabled(host.dev)) {
#if HAS_BOOST
		bool active;

		ret = bq24259_otg_is_enabled(pmic, &active);
		if (ret != 0 || !active) {
			return ret != 0 ? ret : -EIO;
		}
#endif
		return 0;
	}

	/* The bus thread retires the previous class binding asynchronously. */
	if (usbh_msc_ready()) {
		return -EAGAIN;
	}

#if HAS_BOOST
	/* A failed disable retains the Zephyr regulator reference. */
	ret = boost_release();
	if (ret != 0) {
		return ret;
	}
	ret = boost_start();
	if (ret != 0) {
		printk("media: OTG power failed (%d)%s\n", ret,
		       ret == -EBUSY ? ", disconnect external VBUS first" : "");
		goto fail;
	}
#endif

	if (!uhc_is_initialized(host.dev)) {
		ret = usbh_init(&host);
		if (ret != 0) {
			printk("media: USB host init failed (%d)\n", ret);
			goto fail;
		}
	}
	ret = usbh_enable(&host);
	if (ret != 0) {
		printk("media: USB host enable failed (%d)\n", ret);
		goto fail;
	}
	printk("media: USB host enabled, waiting for MSC\n");
	return 0;

fail:
#if HAS_BOOST
	if (boost_release() != 0) {
		printk("media: OTG shutdown failed, check VBUS before reconnecting\n");
	}
#endif
	return ret;
}

static int host_stop(void)
{
#if HAS_BOOST
	bool active;
#endif
	int ret;

	if (media_usb_host_enabled()) {
		ret = usbh_disable(&host);
		if (ret != 0 || uhc_is_enabled(host.dev)) {
			return ret != 0 ? ret : -EIO;
		}
	}
#if HAS_BOOST
	ret = boost_release();
	if (ret == 0) {
		ret = device_is_ready(pmic) ? bq24259_otg_is_enabled(pmic, &active) : -ENODEV;
	}
	if (ret != 0 || active) {
		printk("media: OTG shutdown unconfirmed, check VBUS before reconnecting\n");
		return ret != 0 ? ret : -EIO;
	}
#endif
	/* Leave the stack initialized for the next enable. The controller
	 * posts a removal event and the MSC class clears its ready flag.
	 */
	if (!WAIT_FOR(!usbh_msc_ready(), USEC_PER_SEC, k_msleep(10))) {
		return -ETIMEDOUT;
	}
	return 0;
}

int media_usb_host_set_enabled(bool enable)
{
	return enable ? host_start() : host_stop();
}

void media_usb_host_init(void)
{
#if HAS_BOOST
	printk("media: unplug PC USB, then run 'usb on' on battery power\n");
#else
	int ret = host_start();

	if (ret != 0) {
		printk("media: USB host start failed (%d), retry usb on\n", ret);
	}
#endif
}

#if defined(CONFIG_SHELL)
static int cmd_usb_status(const struct shell *sh, size_t argc, char **argv)
{
	bool ready = device_is_ready(host.dev);
	struct usbh_msc_info info;
	const char *name;
	int index = 0;
	int ret;
#if HAS_BOOST
	bool active;
#endif

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "host=%s usb-stack=%s", ready ? "ready" : "not ready",
		    ready && uhc_is_enabled(host.dev) ? "ready" : "not-started");
#if HAS_BOOST
	ret = device_is_ready(pmic) ? bq24259_otg_is_enabled(pmic, &active) : -ENODEV;
	if (ret != 0) {
		shell_error(sh, "OTG status error=%d", ret);
		return ret;
	}
	shell_print(sh, "otg=%s", active ? "on" : "off");
#endif
	ret = usbh_msc_get_info(&info);
	if (ret == -ENODEV) {
		shell_print(sh, "msc: no device");
	} else if (ret != 0) {
		shell_error(sh, "msc info failed: %d", ret);
		return ret;
	} else {
		shell_print(sh, "msc: %.8s %.16s %.4s %u blocks x %u bytes",
			    info.vendor, info.product, info.revision,
			    (unsigned int)info.block_count, (unsigned int)info.block_size);
	}
	while (fs_readmount(&index, &name) == 0) {
		if (strcmp(name, "/USB:") == 0) {
			shell_print(sh, "/USB: mounted");
			return 0;
		}
	}
	shell_print(sh, "/USB: not mounted");
	return 0;
}

static int cmd_usb_power(const struct shell *sh, size_t argc, char **argv)
{
	bool enable = strcmp(argv[0], "on") == 0;
	int ret;

	ret = media_volume_init();
	if (ret == 0) {
		ret = media_volume_usb_set_enabled(enable);
	}
	if (ret != 0) {
		if (!enable && ret == -EBUSY) {
			shell_error(sh, "USB disk busy (-EBUSY), stop playback or finish I/O");
		} else {
			shell_error(sh, "usb %s failed (%d)", argv[0], ret);
		}
		return ret;
	}
	return cmd_usb_status(sh, argc, argv);
}

SHELL_STATIC_SUBCMD_SET_CREATE(
	usb_cmds,
	SHELL_CMD_ARG(on, NULL, "Start USB host storage", cmd_usb_power, 1, 0),
	SHELL_CMD_ARG(off, NULL, "Unmount the idle USB disk and stop the host", cmd_usb_power, 1, 0),
	SHELL_CMD_ARG(status, NULL, "Show USB power, host, disk and mount status",
		      cmd_usb_status, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_ARG_REGISTER(usb, &usb_cmds, "USB host storage", cmd_usb_status, 1, 0);
#endif /* CONFIG_SHELL */
#endif /* MEDIA_HAS_USB */
