/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: reel_ui_zephyr_private.h.
 */

#ifndef REEL_UI_ZEPHYR_PRIVATE_H
#define REEL_UI_ZEPHYR_PRIVATE_H

#include <zephyr/sys/util.h>

#include "reel_ui.h"

#define ACTION_BIT(action) BIT(action)

struct ui_snapshot {
	char headline[48];
	char detail[64];
	char badge[36];
	char fields[REEL_FIELD_COUNT][44];
	char feedback[76];
	reel_result_t result;
	reel_result_t checks[REEL_SELF_COUNT];
	uint32_t disabled;
	uint8_t level;
	uint8_t control_level;
	bool enabled;
	bool otg_power;
	bool otg_power_valid;
	bool otg_external;
	bool usb_tf_selected;
	bool usb_sharing;
	bool usb_host_access;
};

struct ui_command {
	reel_page_t page;
	reel_action_t action;
	int32_t value;
};


void reel_ui_publish(reel_page_t page, const struct ui_snapshot *view);
bool reel_ui_stop_requested(reel_page_t page);
void reel_ui_sample(reel_page_t page, struct ui_snapshot *view);
int reel_ui_sample_power_rails(struct ui_snapshot *view);
void reel_ui_run_command(const struct ui_command *command, struct ui_snapshot *view, uint8_t audio_level);
void reel_ui_report_result(struct ui_snapshot *view, int ret, const char *success);

#endif
