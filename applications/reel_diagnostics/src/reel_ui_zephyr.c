/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: reel_ui_zephyr.c.
 */


#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "reel_backend.h"
#include "reel_ui_zephyr_private.h"

#include <lvgl_zephyr.h>

#include "app_watchdog.h"

#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define UI_REFRESH_MS 900

BUILD_ASSERT(DT_PROP(DISPLAY_NODE, width) == 480 && DT_PROP(DISPLAY_NODE, height) == 800);
BUILD_ASSERT(REEL_USB_SHARE < 32);

K_MUTEX_DEFINE(snapshot_lock);
K_MSGQ_DEFINE(commands, sizeof(struct ui_command), 8, 4);
K_SEM_DEFINE(worker_wake, 0, 1);
K_THREAD_STACK_DEFINE(worker_stack, 8192);

static struct k_thread worker;
static struct ui_snapshot page_state[REEL_PAGE_COUNT];
static struct ui_snapshot view_copy; /* Owned by the LVGL thread. */
static atomic_t active_page;
static atomic_t pending_pages;
static atomic_t stop_pages;
static atomic_t brightness_request = ATOMIC_INIT(-1);
static atomic_t audio_level = ATOMIC_INIT(CONFIG_REEL_AUDIO_DEFAULT_VOLUME);

static struct ui_snapshot get_snapshot(reel_page_t page)
{
	struct ui_snapshot copy;

	k_mutex_lock(&snapshot_lock, K_FOREVER);
	copy = page_state[page];
	k_mutex_unlock(&snapshot_lock);
	return copy;
}

void reel_ui_publish(reel_page_t page, const struct ui_snapshot *v)
{
	k_mutex_lock(&snapshot_lock, K_FOREVER);
	page_state[page] = *v;
	k_mutex_unlock(&snapshot_lock);
}

bool reel_ui_stop_requested(reel_page_t page)
{
	return atomic_test_bit(&stop_pages, page);
}

static void worker_main(void *a, void *b, void *c)
{
	reel_page_t last = REEL_PAGE_COUNT;
	int64_t last_sample = 0;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		struct ui_command command;
		int32_t brightness = atomic_set(&brightness_request, -1);

		if (brightness >= 0) {
			int ret = reel_display_set_brightness((uint8_t)DIV_ROUND_CLOSEST(brightness * 255, 100));
			struct ui_snapshot display = get_snapshot(REEL_DISPLAY);

			reel_ui_sample(REEL_DISPLAY, &display);
			if (ret) {
				reel_ui_report_result(&display, ret, "");
			}
			reel_ui_publish(REEL_DISPLAY, &display);
		}
		while (k_msgq_get(&commands, &command, K_NO_WAIT) == 0) {
			struct ui_snapshot snapshot = get_snapshot(command.page);

			reel_ui_run_command(&command, &snapshot, (uint8_t)atomic_get(&audio_level));
			reel_ui_sample(command.page, &snapshot);
			reel_ui_publish(command.page, &snapshot);
			atomic_clear_bit(&pending_pages, command.page);
		}
		reel_page_t page = (reel_page_t)atomic_get(&active_page);
		int64_t now = k_uptime_get();
		bool live = page == REEL_DISPLAY || page == REEL_CHARGER || page == REEL_GAUGE ||
			    page == REEL_AUDIO || page == REEL_USB_DEVICE || page == REEL_USB_HOST;

		if (page != last || (live && now - last_sample >= UI_REFRESH_MS)) {
			struct ui_snapshot snapshot = get_snapshot(page);

			reel_ui_sample(page, &snapshot);
			reel_ui_publish(page, &snapshot);
			last = page;
			last_sample = now;
		}
		k_sem_take(&worker_wake, live ? K_MSEC(UI_REFRESH_MS) : K_FOREVER);
	}
}

static void read_view(void *context, reel_page_t page, reel_view_t *view)
{
	ARG_UNUSED(context);
	if (atomic_set(&active_page, page) != (atomic_val_t)page) {
		k_sem_give(&worker_wake);
	}
	view_copy = get_snapshot(page);
	view->headline = view_copy.headline[0] ? view_copy.headline : NULL;
	view->detail = view_copy.detail[0] ? view_copy.detail : NULL;
	view->badge = view_copy.badge[0] ? view_copy.badge : "";
	view->feedback = view_copy.feedback[0] ? view_copy.feedback : NULL;
	for (unsigned i = 0; i < REEL_FIELD_COUNT; ++i) {
		view->fields[i] = view_copy.fields[i][0] ? view_copy.fields[i] : NULL;
	}
	memcpy(view->checks, view_copy.checks, sizeof(view->checks));
	view->result = view_copy.result;
	view->disabled_actions = view_copy.disabled;
	bool pending = atomic_test_bit(&pending_pages, page);

	view->enabled = view_copy.enabled && !pending;
	if (pending && page == REEL_AUDIO) {
		view->disabled_actions |= ACTION_BIT(REEL_AUDIO_LOOP);
	}
	if (!pending && (page == REEL_SELF || page == REEL_AUDIO)) {
		view->disabled_actions |= ACTION_BIT(REEL_STOP);
	}
	view->level = view_copy.level;
	view->control_level = view_copy.control_level;
	view->otg_power = view_copy.otg_power;
	view->otg_power_valid = view_copy.otg_power_valid;
	view->otg_external = view_copy.otg_external;
	view->usb_tf_selected = view_copy.usb_tf_selected;
	view->usb_sharing = view_copy.usb_sharing;
	view->usb_host_access = view_copy.usb_host_access;
	if (page == REEL_USB_DEVICE && pending) {
		view->disabled_actions |= ACTION_BIT(REEL_USB_SELECT_MEDIA) | ACTION_BIT(REEL_USB_SHARE);
	}
	if (page == REEL_AUDIO) {
		view->control_level = (uint8_t)atomic_get(&audio_level);
	} else if (page == REEL_DISPLAY) {
		atomic_val_t requested = atomic_get(&brightness_request);

		if (requested >= 0) {
			view->control_level = (uint8_t)requested;
		}
	}
}

static void request(void *context, reel_page_t page, reel_action_t action, int32_t value)
{
	ARG_UNUSED(context);
	if (action == REEL_STOP) {
		atomic_set_bit(&stop_pages, page);
		return;
	}
	if (action == REEL_BACKLIGHT) {
		atomic_set(&brightness_request, CLAMP(value, 0, 100));
		k_sem_give(&worker_wake);
		return;
	}
	if (action == REEL_AUDIO_LEVEL) {
		atomic_set(&audio_level, CLAMP(value, 0, 100));
		return;
	}
	if (action == REEL_FULL_PATTERN || action == REEL_VIDEO_INPUT) {
		return;
	}
	if (atomic_test_and_set_bit(&pending_pages, page)) {
		return;
	}
	atomic_clear_bit(&stop_pages, page);
	struct ui_command command = { .page = page, .action = action, .value = value };

	if (k_msgq_put(&commands, &command, K_NO_WAIT) != 0) {
		struct ui_snapshot snapshot = get_snapshot(page);

		reel_ui_report_result(&snapshot, -EBUSY, "");
		reel_ui_publish(page, &snapshot);
		atomic_clear_bit(&pending_pages, page);
		return;
	}
	k_sem_give(&worker_wake);
}

static void watchdog_ping_cb(lv_timer_t *timer)
{
	ARG_UNUSED(timer);

	app_watchdog_ping();
}

int reel_ui_run(void)
{
	static const reel_ui_port_t port = { .read = read_view, .action = request };
	const struct device *dev = DEVICE_DT_GET(DISPLAY_NODE);
	lv_display_t *display = lv_display_get_default();
	int ret;

	if (!device_is_ready(dev) || !display ||
	    lv_display_get_color_format(display) != LV_COLOR_FORMAT_RGB565) {
		return -ENODEV;
	}
	page_state[REEL_SELF].enabled = true;
	strcpy(page_state[REEL_SELF].detail, "准备就绪");
	page_state[REEL_WIFI].result = REEL_UNSUPPORTED;
	strcpy(page_state[REEL_WIFI].feedback, "ESP32-C3 驱动待接入");
	page_state[REEL_CVBS].result = REEL_UNSUPPORTED;
	page_state[REEL_CSI].result = REEL_UNSUPPORTED;
	strcpy(page_state[REEL_CVBS].headline, "驱动待接入");
	strcpy(page_state[REEL_CSI].headline, "驱动待接入");
	reel_ui_sample(REEL_DISPLAY, &page_state[REEL_DISPLAY]);
	reel_display_set_ui_active(true);
	lvgl_lock();
	reel_ui_init(&port);
	/* Ping the shared watchdog keeper from the UI tick. */
	(void)lv_timer_create(watchdog_ping_cb, 1000, NULL);
	lv_refr_now(display);
	lvgl_unlock();
	ret = display_blanking_off(dev);
	if (ret != 0) {
		reel_display_set_ui_active(false);
		return ret;
	}
	k_thread_create(&worker, worker_stack, K_THREAD_STACK_SIZEOF(worker_stack), worker_main,
			NULL, NULL, NULL, K_PRIO_PREEMPT(8), 0, K_NO_WAIT);
	printk("reel: LVGL touch UI ready (480x800 RGB565)\n");

	/* CONFIG_LV_Z_RUN_LVGL_ON_WORKQUEUE drives lv_timer_handler() in the
	 * LVGL workqueue; the worker thread feeds the UI snapshots. */
	return 0;
}
