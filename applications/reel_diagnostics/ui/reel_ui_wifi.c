/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui_wifi.c.
 */

#include "reel_ui_private.h"

#include <stdio.h>
#include <string.h>

enum { WIFI_LIST_TOP = 288, WIFI_ROW_HEIGHT = 77 };

static struct {
    lv_obj_t *list, *scan, *scan_text, *section, *disconnect;
    lv_obj_t *rows[REEL_WIFI_NETWORK_LIMIT];
    lv_obj_t *names[REEL_WIFI_NETWORK_LIMIT], *security[REEL_WIFI_NETWORK_LIMIT];
    lv_obj_t *signals[REEL_WIFI_NETWORK_LIMIT], *badges[REEL_WIFI_NETWORK_LIMIT];
    lv_obj_t *arrows[REEL_WIFI_NETWORK_LIMIT];
    lv_obj_t *dialog, *password, *password_hint, *join, *visibility;
    lv_group_t *dialog_group, *page_group;
    reel_wifi_network_t selected;
} wifi_ui;

static void wifi_move_focus(lv_group_t *from, lv_group_t *to)
{
    if (from) {
        for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
            if (lv_indev_get_group(indev) == from) {
                lv_indev_set_group(indev, to);
            }
        }
    }
}

static void wifi_close_dialog(void)
{
    if (!wifi_ui.dialog) {
        return;
    }
    wifi_move_focus(wifi_ui.dialog_group, wifi_ui.page_group);
    lv_obj_delete_async(wifi_ui.dialog);
    lv_obj_set_hidden(wifi_ui.dialog, true);
    if (wifi_ui.dialog_group) {
        lv_group_delete(wifi_ui.dialog_group);
        wifi_ui.dialog_group = NULL;
    }
    wifi_ui.dialog = NULL;
}

static void wifi_password_changed(lv_event_t *event)
{
    (void)event;
    const char *text = lv_textarea_get_text(wifi_ui.password);
    size_t length = strlen(text);
    bool hex = length == 64 && strspn(text, "0123456789abcdefABCDEF") == length;
    bool wpa2 = wifi_ui.selected.auth == REEL_WIFI_WPA2;
    bool valid = (length >= 8 && length <= 63) || (wpa2 && hex);
    if (length == 64 && !valid) {
        reel_ui_set_text(wifi_ui.password_hint, wpa2 ? "64 位密钥须为十六进制" : "密码须为 8–63 个字符");
    } else {
        reel_ui_set_text(wifi_ui.password_hint, reel_ui.port.simulated ? "模拟密码  reelreel" : "");
    }
    reel_ui_enable_obj(wifi_ui.join, valid);
}

static void wifi_toggle_password(lv_event_t *event)
{
    (void)event;
    bool reveal = lv_textarea_get_password_mode(wifi_ui.password);
    lv_textarea_set_password_mode(wifi_ui.password, !reveal);
    reel_ui_set_text(wifi_ui.visibility, reveal ? "隐藏" : "显示");
}

static void wifi_submit(lv_event_t *event)
{
    (void)event;
    if (wifi_ui.dialog && !lv_obj_has_state(wifi_ui.join, LV_STATE_DISABLED)) {
        reel_ui.port.wifi_join(reel_ui.port.context, &wifi_ui.selected, lv_textarea_get_text(wifi_ui.password));
        wifi_close_dialog();
        reel_view_t view = {0};

    reel_ui.port.read(reel_ui.port.context, reel_ui.page, &view);
    reel_ui_update_wifi(&view);
    }
}

static void wifi_cancel(lv_event_t *event)
{
    (void)event;
    wifi_close_dialog();
}

static void wifi_password_dialog(void)
{
    wifi_ui.page_group = lv_group_get_default();
    if (wifi_ui.page_group) {
        wifi_ui.dialog_group = lv_group_create();
        lv_group_set_default(wifi_ui.dialog_group);
    }
    lv_obj_t *shade = reel_ui_box(reel_ui.screen, 0, 0, W, H, INK, 0);
    lv_obj_set_clickable(shade, true);
    lv_obj_set_style_bg_opa(shade, LV_OPA_40, 0);
    wifi_ui.dialog = shade;
    lv_obj_t *panel = reel_ui_box(shade, M, 207, CW, 567, PAPER, 25);
    reel_ui_label(panel, 22, 16, CW - 44, "连接网络", &reel_font_title, INK);
    reel_ui_label(panel, 22, 59, CW - 44, wifi_ui.selected.ssid, &reel_font_body, ACCENT);

    lv_obj_t *password = lv_textarea_create(panel);
    wifi_ui.password = password;
    lv_obj_set_pos(password, 22, 104);
    lv_obj_set_size(password, CW - 44, 58);
    lv_obj_set_style_text_font(password, &reel_font_body, 0);
    lv_obj_set_style_bg_color(password, reel_ui_color(CARD), 0);
    lv_obj_set_style_radius(password, 13, 0);
    lv_obj_set_style_border_width(password, 0, 0);
    lv_obj_set_style_pad_top(password, 13, 0);
    lv_obj_set_style_pad_right(password, 86, 0);
    lv_textarea_set_one_line(password, true);
    lv_textarea_set_password_mode(password, true);
    lv_textarea_set_password_show_time(password, 0);
    lv_textarea_set_placeholder_text(password, "输入密码");
    lv_textarea_set_accepted_chars(password,
        " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~");
    lv_textarea_set_max_length(password, 64);
    lv_obj_t *visibility = reel_ui_button(panel, CW - 95, 111, 63, 44, "显示", false,
                                  wifi_toggle_password, 0);
    wifi_ui.visibility = lv_obj_get_child(visibility, 0);
    wifi_ui.password_hint = reel_ui_label(panel, 23, 171, CW - 46, "", &reel_font_body, MUTED);
    reel_ui_button(panel, 22, 210, 190, 53, "取消", false, wifi_cancel, 0);
    wifi_ui.join = reel_ui_button(panel, 224, 210, 190, 53, "连接", true, wifi_submit, 0);

    lv_obj_t *keyboard = lv_keyboard_create(panel);
    lv_obj_set_align(keyboard, LV_ALIGN_TOP_LEFT);
    lv_obj_set_size(keyboard, CW - 26, 277);
    lv_obj_set_pos(keyboard, 13, 277);
    lv_obj_set_style_bg_color(keyboard, reel_ui_color(SOFT), 0);
    lv_obj_set_style_radius(keyboard, 16, 0);
    lv_obj_set_style_bg_color(keyboard, reel_ui_color(WHITE), LV_PART_ITEMS);
    lv_obj_set_style_text_color(keyboard, reel_ui_color(INK), LV_PART_ITEMS);
    lv_obj_set_style_text_font(keyboard, &lv_font_montserrat_18, LV_PART_ITEMS);
    lv_keyboard_set_textarea(keyboard, password);
    lv_obj_add_event_cb(keyboard, wifi_submit, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(keyboard, wifi_cancel, LV_EVENT_CANCEL, NULL);
    lv_obj_add_event_cb(password, wifi_password_changed, LV_EVENT_VALUE_CHANGED, NULL);
    wifi_password_changed(NULL);
    if (wifi_ui.dialog_group) {
        lv_group_set_default(wifi_ui.page_group);
        wifi_move_focus(wifi_ui.page_group, wifi_ui.dialog_group);
        lv_group_focus_obj(password);
    }
}

static void wifi_select(lv_event_t *event)
{
    unsigned index = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    reel_view_t v = {0};
    reel_ui.port.read(reel_ui.port.context, REEL_WIFI, &v);
    if (!reel_ui.port.wifi_join || !v.networks || index >= v.network_count ||
        v.result != REEL_PASS || v.wifi_link == REEL_WIFI_CONNECTING || wifi_ui.dialog) {
        return;
    }
    const reel_wifi_network_t *network = &v.networks[index];
    if (v.wifi_link == REEL_WIFI_CONNECTED && v.wifi_ssid && strcmp(v.wifi_ssid, network->ssid) == 0) {
        return;
    }
    wifi_ui.selected = *network;
    if (wifi_ui.selected.auth == REEL_WIFI_OPEN) {
        reel_ui.port.wifi_join(reel_ui.port.context, &wifi_ui.selected, "");
        reel_view_t view = {0};

    reel_ui.port.read(reel_ui.port.context, reel_ui.page, &view);
    reel_ui_update_wifi(&view);
    } else if (wifi_ui.selected.auth == REEL_WIFI_WPA2 || wifi_ui.selected.auth == REEL_WIFI_WPA3) {
        wifi_password_dialog();
    }
}

void reel_ui_show_wifi(void)
{
    reel_ui_header("Wi-Fi");
    lv_obj_t *card = reel_ui_box(reel_ui.screen, M, 86, CW, 143, CARD, 21);
    lv_obj_t *badge = reel_ui_box(card, 18, 19, 56, 56, SOFT, 28);
    reel_ui_center(reel_ui_label(badge, 0, 0, 50, LV_SYMBOL_WIFI, &lv_font_montserrat_24, ACCENT));
    reel_ui_label(card, 89, 15, 225, reel_ui.port.simulated ? "ESP32-C3 · SPI · 模拟" : "ESP32-C3 · SPI",
          &reel_font_body, MUTED);
    reel_ui.hero = reel_ui_label(card, 89, 44, CW - 111, "", &reel_font_title, INK);
    reel_ui.detail = reel_ui_label(card, 89, 88, CW - 111, "", &reel_font_body, MUTED);
    wifi_ui.disconnect = reel_ui_button(reel_ui.screen, W - M - 101, 244, 101, 36, "断开", false,
                                reel_ui_request, reel_ui_binding(REEL_WIFI_DISCONNECT, 0));
    reel_ui_label(reel_ui.screen, M + 1, 245, 300, "可用网络", &reel_font_title, INK);
    wifi_ui.section = reel_ui_label(reel_ui.screen, M + 2, WIFI_LIST_TOP + 8, CW - 4, "", &reel_font_body, MUTED);
    wifi_ui.list = reel_ui_box(reel_ui.screen, M, WIFI_LIST_TOP, CW, 374, PAPER, 0);
    lv_obj_set_scrollable(wifi_ui.list, true);
    lv_obj_set_scroll_dir(wifi_ui.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(wifi_ui.list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(wifi_ui.list, reel_ui_color(LINE), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(wifi_ui.list, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(wifi_ui.list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(wifi_ui.list, 3, LV_PART_SCROLLBAR);
    for (unsigned i = 0; i < REEL_WIFI_NETWORK_LIMIT; ++i) {
        lv_obj_t *item = reel_ui_box(wifi_ui.list, 0, (int)i * (WIFI_ROW_HEIGHT + 8), CW - 8,
                             WIFI_ROW_HEIGHT, CARD, 16);
        wifi_ui.rows[i] = item;
        wifi_ui.badges[i] = reel_ui_label(item, 16, 26, 25, LV_SYMBOL_WIFI, &lv_font_montserrat_18, ACCENT);
        wifi_ui.names[i] = reel_ui_label(item, 50, 9, 250, "", &reel_font_body, INK);
        wifi_ui.security[i] = reel_ui_label(item, 50, 38, 250, "", &reel_font_body, MUTED);
        wifi_ui.signals[i] = reel_ui_label(item, 286, 26, 100, "", &reel_font_body, MUTED);
        lv_obj_set_style_text_align(wifi_ui.signals[i], LV_TEXT_ALIGN_RIGHT, 0);
        wifi_ui.arrows[i] = reel_ui_label(item, CW - 36, 27, 21, LV_SYMBOL_RIGHT,
                                  &lv_font_montserrat_14, MUTED);
        reel_ui_make_button(item, wifi_select, i);
    }
    reel_ui.feedback = reel_ui_label(reel_ui.screen, M + 2, 670, CW - 4, "", &reel_font_body, MUTED);
    wifi_ui.scan = reel_ui_button(reel_ui.screen, M, 708, CW, 66, "扫描网络", true,
                          reel_ui_request, reel_ui_binding(REEL_WIFI_SCAN, 0));
    wifi_ui.scan_text = lv_obj_get_child(wifi_ui.scan, 0);
}

void reel_ui_update_wifi(const reel_view_t *v)
{
    static const char *const auth[] = { "开放网络", "WPA2", "WPA3", "暂不支持" };
    bool scanning = v->result == REEL_RUNNING;
    bool connecting = v->wifi_link == REEL_WIFI_CONNECTING;
    bool connected = v->wifi_link == REEL_WIFI_CONNECTED;
    bool failed = v->wifi_link == REEL_WIFI_JOIN_FAILED;
    bool have_results = v->result == REEL_PASS && v->networks && v->network_count;
    const char *empty = v->result == REEL_UNSUPPORTED ? "无线模块暂不可用" :
                        v->result == REEL_FAIL ? "扫描失败，请重试" :
                        scanning ? "正在查找附近的网络…" :
                        v->result == REEL_PASS ? "附近没有找到网络" : "扫描以查找附近的网络";
    reel_ui_set_text(reel_ui.hero, connected || connecting || failed ? v->wifi_ssid : "未连接");
    reel_ui_set_text(reel_ui.detail, connected ? v->wifi_address : connecting ? "正在连接…" :
             failed ? "连接失败" : "选择网络后连接");
    reel_ui_set_text(reel_ui.feedback, v->feedback ? v->feedback : "");
    reel_ui_set_text(wifi_ui.section, empty);
    reel_ui_set_text(wifi_ui.scan_text, scanning ? "正在扫描…" : v->result == REEL_PASS ? "重新扫描" : "扫描网络");
    reel_ui_enable_obj(wifi_ui.scan, v->enabled && !scanning && !connecting);
    lv_obj_set_hidden(wifi_ui.disconnect, !connected);
    lv_obj_set_hidden(wifi_ui.section, have_results);
    lv_obj_set_hidden(wifi_ui.list, !have_results);
    for (unsigned i = 0; i < REEL_WIFI_NETWORK_LIMIT; ++i) {
        bool visible = have_results && i < v->network_count;
        lv_obj_set_hidden(wifi_ui.rows[i], !visible);
        if (visible) {
            const reel_wifi_network_t *network = &v->networks[i];
            unsigned security = network->auth;
            if (security >= sizeof(auth) / sizeof(auth[0])) {
                security = REEL_WIFI_AUTH_UNSUPPORTED;
            }
            bool active = connected && v->wifi_ssid && strcmp(v->wifi_ssid, network->ssid) == 0;
            char signal[16];
            snprintf(signal, sizeof(signal), "%d dBm", (int)network->rssi);
            reel_ui_set_text(wifi_ui.names[i], network->ssid);
            reel_ui_set_text(wifi_ui.security[i], active ? "已连接" : auth[security]);
            reel_ui_set_text(wifi_ui.badges[i], active ? LV_SYMBOL_OK : LV_SYMBOL_WIFI);
            lv_obj_set_style_text_color(wifi_ui.badges[i], reel_ui_color(active ? GREEN : ACCENT), 0);
            reel_ui_set_text(wifi_ui.signals[i], signal);
            lv_obj_set_hidden(wifi_ui.arrows[i], active);
            reel_ui_enable_obj(wifi_ui.rows[i], !connecting && reel_ui.port.wifi_join &&
                       security != REEL_WIFI_AUTH_UNSUPPORTED);
        }
    }
}

void reel_ui_reset_wifi(void)
{
    wifi_close_dialog();
    memset(&wifi_ui, 0, sizeof(wifi_ui));
}
