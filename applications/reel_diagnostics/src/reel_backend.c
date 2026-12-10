/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics backend core: capability table and safe self-test
 * orchestration.  Hardware access lives in the per-subsystem modules.
 */

#include <errno.h>
#include <stddef.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "reel_backend.h"
#include "reel_internal.h"

K_MUTEX_DEFINE(reel_dma_busy_lock);

static const char *const cap_names[REEL_CAP_COUNT] = {
	[REEL_CAP_DISPLAY] = "display",
	[REEL_CAP_BACKLIGHT] = "backlight",
	[REEL_CAP_TOUCH] = "touch",
	[REEL_CAP_AUDIO] = "audio",
	[REEL_CAP_STORAGE_NOR] = "storage-nor",
	[REEL_CAP_STORAGE_TF] = "storage-tf",
	[REEL_CAP_USB_DEVICE] = "usb-device",
	[REEL_CAP_USB_HOST] = "usb-host",
	[REEL_CAP_ESP32_C3] = "esp32-c3",
	[REEL_CAP_VIDEO_CVBS] = "video-cvbs",
	[REEL_CAP_VIDEO_CSI] = "video-csi",
	[REEL_CAP_UART2] = "uart2",
	[REEL_CAP_TWI0] = "twi0",
	[REEL_CAP_DMA] = "dma",
	[REEL_CAP_GPIO] = "gpio",
	[REEL_CAP_PMIC] = "pmic",
};

static void cap_static(struct reel_cap_info *cap, enum reel_cap_id id,
		       enum reel_avail avail, const char *reason)
{
	cap->name = cap_names[id];
	cap->avail = avail;
	cap->reason = reason;
	cap->device = NULL;
}

struct reel_cap_info reel_cap_info(enum reel_cap_id id)
{
	struct reel_cap_info cap;

	if (id >= REEL_CAP_COUNT) {
		cap_static(&cap, REEL_CAP_COUNT - 1, REEL_AVAIL_UNSUPPORTED,
			   "invalid capability id");
		return cap;
	}

	switch (id) {
	case REEL_CAP_DISPLAY:
		reel_cap_display(&cap);
		break;
	case REEL_CAP_BACKLIGHT:
		reel_cap_backlight(&cap);
		break;
	case REEL_CAP_TOUCH:
		reel_cap_touch(&cap);
		break;
	case REEL_CAP_AUDIO:
		reel_cap_audio(&cap);
		break;
	case REEL_CAP_STORAGE_NOR:
		reel_cap_nor(&cap);
		break;
	case REEL_CAP_STORAGE_TF:
		reel_cap_tf(&cap);
		break;
	case REEL_CAP_USB_DEVICE:
		reel_cap_usb_device(&cap);
		break;
	case REEL_CAP_USB_HOST:
		reel_cap_usb_host(&cap);
		break;
	case REEL_CAP_ESP32_C3:
		cap_static(&cap, id, REEL_AVAIL_UNSUPPORTED,
			   "no ESP32-C3 devicetree node, driver or documented wiring");
		break;
	case REEL_CAP_VIDEO_CVBS:
		cap_static(&cap, id, REEL_AVAIL_UNSUPPORTED,
			   "no suniv TVD/CVBS input driver in this build");
		break;
	case REEL_CAP_VIDEO_CSI:
		cap_static(&cap, id, REEL_AVAIL_UNSUPPORTED,
			   "no CSI driver or devicetree node in this build");
		break;
	case REEL_CAP_UART2:
		reel_cap_uart2(&cap);
		break;
	case REEL_CAP_TWI0:
		reel_cap_twi0(&cap);
		break;
	case REEL_CAP_DMA:
		reel_cap_dma(&cap);
		break;
	case REEL_CAP_GPIO:
		reel_cap_gpio(&cap);
		break;
	case REEL_CAP_PMIC:
		reel_cap_pmic(&cap);
		break;
	default:
		cap_static(&cap, id, REEL_AVAIL_UNSUPPORTED, "unknown capability");
		break;
	}

	return cap;
}

static void summary_add(struct reel_test_summary *summary,
			const struct reel_test_result *result)
{
	if (summary == NULL) {
		return;
	}

	switch (result->verdict) {
	case REEL_TEST_PASS:
		summary->passed++;
		break;
	case REEL_TEST_SKIP:
		summary->skipped++;
		break;
	case REEL_TEST_FAIL:
		summary->failed++;
		break;
	}
}

static int quick_test(enum reel_cap_id id, const char **detail)
{
	switch (id) {
	case REEL_CAP_DISPLAY:
		return reel_quick_display(detail);
	case REEL_CAP_BACKLIGHT:
		return reel_quick_backlight(detail);
	case REEL_CAP_TOUCH:
		return reel_quick_touch(detail);
	case REEL_CAP_AUDIO:
		return reel_quick_audio(detail);
	case REEL_CAP_STORAGE_NOR:
		return reel_quick_nor(detail);
	case REEL_CAP_STORAGE_TF:
		return reel_quick_tf(detail);
	case REEL_CAP_USB_DEVICE:
	case REEL_CAP_USB_HOST:
		return reel_quick_usb(detail);
	case REEL_CAP_UART2:
		return reel_quick_uart2(detail);
	case REEL_CAP_TWI0:
		return reel_quick_twi0(detail);
	case REEL_CAP_DMA:
		return reel_quick_dma(detail);
	case REEL_CAP_GPIO:
		return reel_quick_gpio(detail);
	case REEL_CAP_PMIC:
		return reel_quick_pmic(detail);
	default:
		return -ENOTSUP;
	}
}

int reel_selftest_run_controlled(reel_test_report_fn fn, bool (*stop)(void *),
				 void *user, struct reel_test_summary *summary)
{
	struct reel_test_summary local = {0};
	int failures = 0;

	for (enum reel_cap_id id = 0; id < REEL_CAP_COUNT; id++) {
		struct reel_cap_info cap = reel_cap_info(id);
		const char *detail = NULL;
		struct reel_test_result result;
		int ret;

		if (stop && stop(user)) {
			if (summary != NULL) {
				*summary = local;
			}
			return -ECANCELED;
		}
		if (cap.avail != REEL_AVAIL_READY) {
			result.verdict = REEL_TEST_SKIP;
			result.err = -ENOTSUP;
			result.detail = cap.reason != NULL ? cap.reason :
							     "capability not ready";
		} else {
			ret = quick_test(id, &detail);

			if (ret == 0) {
				result.verdict = REEL_TEST_PASS;
				result.err = 0;
				result.detail = detail;
			} else if (ret == -ENOTSUP || ret == -ENODEV) {
				result.verdict = REEL_TEST_SKIP;
				result.err = ret;
				result.detail = detail;
			} else {
				result.verdict = REEL_TEST_FAIL;
				result.err = ret;
				result.detail = detail;
				failures++;
			}
		}

		summary_add(&local, &result);
		if (fn != NULL) {
			fn(id, &result, user);
		}
	}

	if (summary != NULL) {
		*summary = local;
	}

	return failures;
}

int reel_selftest_run(reel_test_report_fn fn, void *user,
		      struct reel_test_summary *summary)
{
	return reel_selftest_run_controlled(fn, NULL, user, summary);
}

void reel_backend_init(void)
{
	printk("reel: diagnostics backend initialized\n");
}
