/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Touch backend: consumes the standard Zephyr input device created from the
 * chosen GT911 node.  Events are copied into a fixed queue so a UI adapter can
 * poll them without depending on input subsystem threading details.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>

#include "reel_backend.h"
#include "reel_internal.h"

#if IS_ENABLED(CONFIG_INPUT) && IS_ENABLED(CONFIG_INPUT_GT911) && \
	DT_HAS_CHOSEN(zephyr_touch)
#define REEL_HAS_TOUCH 1

static const struct device *const touch_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_touch));

K_MSGQ_DEFINE(touch_queue, sizeof(struct reel_touch_event), 16, 4);

static struct k_spinlock touch_lock;
static struct reel_touch_status touch_status;

static void touch_input_cb(struct input_event *evt, void *user_data)
{
	struct reel_touch_event event = {
		.type = evt->type,
		.code = evt->code,
		.value = evt->value,
		.timestamp_ms = k_uptime_get(),
	};
	k_spinlock_key_t key;

	ARG_UNUSED(user_data);

	key = k_spin_lock(&touch_lock);
	touch_status.events++;
	touch_status.last_event_ms = event.timestamp_ms;

	if (evt->type == INPUT_EV_ABS && evt->code == INPUT_ABS_X) {
		touch_status.last_x = (uint16_t)evt->value;
	}
	if (evt->type == INPUT_EV_ABS && evt->code == INPUT_ABS_Y) {
		touch_status.last_y = (uint16_t)evt->value;
	}
	if (evt->type == INPUT_EV_KEY && evt->code == INPUT_BTN_TOUCH) {
		touch_status.pressed = evt->value != 0;
		if (evt->value != 0) {
			touch_status.presses++;
		}
	}
	k_spin_unlock(&touch_lock, key);

	/* Drop the oldest event if the consumer is not keeping up; diagnostics
	 * must never block the input thread. */
	if (k_msgq_put(&touch_queue, &event, K_NO_WAIT) != 0) {
		struct reel_touch_event oldest;

		(void)k_msgq_get(&touch_queue, &oldest, K_NO_WAIT);
		(void)k_msgq_put(&touch_queue, &event, K_NO_WAIT);
	}
}

INPUT_CALLBACK_DEFINE(touch_dev, touch_input_cb, NULL);

#else
#define REEL_HAS_TOUCH 0
#endif

void reel_cap_touch(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "touch" };

#if REEL_HAS_TOUCH
	if (!device_is_ready(touch_dev)) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "GT911 input device not ready";
		cap->device = touch_dev->name;
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = touch_dev->name;
#else
	cap->avail = REEL_AVAIL_DISABLED;
	cap->reason = "CONFIG_INPUT_GT911 not enabled or no chosen touch node";
#endif
}

void reel_touch_get_status(struct reel_touch_status *out)
{
	if (out == NULL) {
		return;
	}

#if REEL_HAS_TOUCH
	k_spinlock_key_t key = k_spin_lock(&touch_lock);

	*out = touch_status;
	k_spin_unlock(&touch_lock, key);
#else
	*out = (struct reel_touch_status){0};
#endif
}

int reel_touch_read(struct reel_touch_event *ev, uint32_t timeout_ms)
{
	if (ev == NULL) {
		return -EINVAL;
	}

#if REEL_HAS_TOUCH
	if (!device_is_ready(touch_dev)) {
		return -ENOTSUP;
	}

	return k_msgq_get(&touch_queue, ev,
			  timeout_ms == 0U ? K_NO_WAIT : K_MSEC(timeout_ms));
#else
	ARG_UNUSED(timeout_ms);
	return -ENOTSUP;
#endif
}

int reel_quick_touch(const char **detail)
{
#if REEL_HAS_TOUCH
	if (!device_is_ready(touch_dev)) {
		*detail = "GT911 input device not ready";
		return -ENODEV;
	}

	/* Readiness is checked; real touch input needs an operator and is not
	 * part of the unattended self-test. */
	*detail = "GT911 ready; physical touch is not exercised by self-test";
	return -ENOTSUP;
#else
	*detail = "CONFIG_INPUT_GT911 not enabled or no chosen touch node";
	return -ENOTSUP;
#endif
}
