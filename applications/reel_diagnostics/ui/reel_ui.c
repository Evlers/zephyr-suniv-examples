/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui.c.
 */

#include "reel_ui_private.h"

#include <stdio.h>
#include <string.h>

static const char *const result_labels[] = {
    "待测试", "测试中", "通过", "失败", "待接设备", "暂不可用", "跳过"
};

struct reel_ui_state reel_ui;

static void update(lv_timer_t *timer);

void reel_ui_request(lv_event_t *event)
{
    uintptr_t action_data = (uintptr_t)lv_event_get_user_data(event);
    reel_ui.port.action(reel_ui.port.context, reel_ui.page, (reel_action_t)(action_data & 0xff),
                   (int32_t)(action_data >> 8));
    if (reel_ui.page == REEL_WIFI) {
        update(NULL);
    }
}

uintptr_t reel_ui_binding(reel_action_t action, unsigned value)
{
    return (uintptr_t)action | ((uintptr_t)value << 8);
}

static void route(void *data)
{
    reel_ui.route_pending = false;
    reel_ui_open((reel_page_t)(uintptr_t)data);
    if (reel_ui.page == REEL_SELF) {
        reel_ui.port.action(reel_ui.port.context, reel_ui.page, REEL_START, 0);
    }
}

void reel_ui_navigate(lv_event_t *event)
{
    if (!reel_ui.route_pending) {
        reel_ui.route_pending = lv_async_call(route, lv_event_get_user_data(event)) == LV_RESULT_OK;
    }
}

static uint32_t result_color(reel_result_t result)
{
    switch (result) {
    case REEL_PASS: return GREEN;
    case REEL_FAIL: return RED;
    case REEL_RUNNING: return ACCENT;
    case REEL_NO_DEVICE: return AMBER;
    default: return MUTED;
    }
}

static void update(lv_timer_t *timer)
{
    (void)timer;
    reel_view_t v = {0};
    reel_ui.port.read(reel_ui.port.context, reel_ui.page, &v);
    if (reel_ui.page == REEL_WIFI) {
        reel_ui_update_wifi(&v);
        return;
    }
    reel_ui_set_text(reel_ui.hero, v.headline);
    reel_ui_set_text(reel_ui.detail, v.detail);
    reel_ui_set_text(reel_ui.badge, v.badge ? v.badge : "");
    reel_ui_set_text(reel_ui.feedback, v.feedback ? v.feedback : "");
    for (unsigned i = 0; i < REEL_FIELD_COUNT; ++i) {
        reel_ui_set_text(reel_ui.fields[i], v.fields[i]);
    }
    if (reel_ui.page == REEL_USB_DEVICE) {
        reel_ui_update_usb_device(&v);
    }
    if (reel_ui.page == REEL_USB_HOST && reel_ui.otg_button_label) {
        const char *label = !v.otg_power_valid ? "OTG 状态不可用" :
                            v.otg_power ? "关闭 OTG 供电" :
                            v.otg_external ? "外部 VBUS 供电" : "开启 OTG 供电";

        reel_ui_set_text(reel_ui.otg_button_label, label);
    }
    if (reel_ui.slider_value) {
        char percent[8];
        snprintf(percent, sizeof(percent), "%u%%", (unsigned)v.control_level);
        reel_ui_set_text(reel_ui.slider_value, percent);
    }
    if (reel_ui.capture) {
        if (v.fields[0]) {
            lv_obj_remove_state(reel_ui.capture, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(reel_ui.capture, LV_STATE_DISABLED);
        }
    }
    for (unsigned i = 0; i < reel_ui.control_count; ++i) {
        bool available = !(v.disabled_actions & (UINT32_C(1) << reel_ui.controls[i].action));
        reel_ui_enable_obj(reel_ui.controls[i].obj, available && (reel_ui.controls[i].obj != reel_ui.primary || v.enabled));
    }
    if (reel_ui.slider) {
        reel_action_t action = reel_ui.page == REEL_DISPLAY ? REEL_BACKLIGHT : REEL_AUDIO_LEVEL;
        reel_ui_enable_obj(reel_ui.slider, !(v.disabled_actions & (UINT32_C(1) << action)));
        if (!lv_obj_has_state(reel_ui.slider, LV_STATE_PRESSED)) {
            lv_slider_set_value(reel_ui.slider, v.control_level, LV_ANIM_OFF);
        }
    }
    if (reel_ui.page == REEL_SELF) {
        unsigned done = 0;
        for (unsigned i = 0; i < REEL_SELF_COUNT; ++i) {
            reel_result_t result = v.checks[i];
            if ((unsigned)result >= REEL_CHECK_COUNT) {
                result = REEL_IDLE;
            }
            done += result == REEL_PASS || result == REEL_FAIL ||
                    result == REEL_NO_DEVICE || result == REEL_UNSUPPORTED || result == REEL_SKIPPED;
            reel_ui_set_text(reel_ui.checks[i], result_labels[result]);
            lv_obj_set_style_text_color(reel_ui.checks[i], reel_ui_color(result_color(result)), 0);
        }
        char text[23];
        snprintf(text, sizeof(text), "%u / %d", done, REEL_SELF_COUNT);
        reel_ui_set_text(reel_ui.count, text);
        lv_arc_set_value(reel_ui.meter, (int32_t)done);
    } else if (reel_ui.meter) {
        lv_bar_set_value(reel_ui.meter, v.level, LV_ANIM_OFF);
    }
}

void reel_ui_open(reel_page_t page)
{
    if ((unsigned)page >= REEL_PAGE_COUNT) {
        return;
    }
    if (reel_ui.page != page && (reel_ui.page == REEL_AUDIO || reel_ui.page == REEL_SELF ||
                            reel_ui.page == REEL_CVBS || reel_ui.page == REEL_CSI)) {
        reel_ui.port.action(reel_ui.port.context, reel_ui.page, REEL_STOP, 0);
    }
    reel_ui_reset_wifi();
    lv_obj_clean(reel_ui.screen);
    reel_ui.page = page;
    reel_ui.hero = reel_ui.detail = reel_ui.feedback = reel_ui.meter = reel_ui.count = reel_ui.primary = reel_ui.badge = NULL;
    reel_ui.capture = reel_ui.slider_value = NULL;
    reel_ui.slider = NULL;
    reel_ui.otg_button_label = NULL;
    reel_ui.usb_share_label = reel_ui.usb_guide = NULL;
    memset(reel_ui.usb_media_buttons, 0, sizeof(reel_ui.usb_media_buttons));
    reel_ui.control_count = 0;
    memset(reel_ui.fields, 0, sizeof(reel_ui.fields));
    memset(reel_ui.checks, 0, sizeof(reel_ui.checks));
    switch (page) {
    case REEL_HOME: reel_ui_show_home(); break;
    case REEL_SELF: reel_ui_show_self_test(); break;
    case REEL_DISPLAY: reel_ui_show_display(); break;
    case REEL_TOUCH: reel_ui_show_touch(); break;
    case REEL_CHARGER: case REEL_GAUGE: case REEL_RAILS: reel_ui_show_power(); break;
    case REEL_AUDIO: reel_ui_show_audio(); break;
    case REEL_TF: case REEL_NOR: reel_ui_show_storage(); break;
    case REEL_USB_DEVICE: case REEL_USB_HOST: reel_ui_show_usb(); break;
    case REEL_WIFI: reel_ui_show_wifi(); break;
    case REEL_CVBS: case REEL_CSI: reel_ui_show_video(); break;
    case REEL_SYSTEM: reel_ui_show_system(); break;
    default: break;
    }
    update(NULL);
    lv_obj_update_layout(reel_ui.screen);
}

reel_page_t reel_ui_page(void)
{
    return reel_ui.page;
}

void reel_ui_init(const reel_ui_port_t *port)
{
    reel_ui.port = *port;
    reel_ui.screen = lv_screen_active();
    lv_obj_set_scrollable(reel_ui.screen, false);
    lv_obj_set_style_bg_color(reel_ui.screen, reel_ui_color(PAPER), 0);
    lv_obj_set_style_bg_opa(reel_ui.screen, LV_OPA_COVER, 0);
    reel_ui_open(REEL_HOME);
    lv_timer_create(update, 160, NULL);
}
