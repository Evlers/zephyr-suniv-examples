/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui_overview.c.
 */

#include "reel_ui_private.h"

void reel_ui_show_home(void)
{
    static const char *const names[] = {
        "显示与触摸", "电源", "音频", "存储", "USB", "Wi-Fi", "视频输入", "系统与接口"
    };
    static const char *const icons[] = {
        LV_SYMBOL_IMAGE, LV_SYMBOL_CHARGE, LV_SYMBOL_AUDIO, LV_SYMBOL_SD_CARD,
        LV_SYMBOL_USB, LV_SYMBOL_WIFI, LV_SYMBOL_VIDEO, LV_SYMBOL_SETTINGS
    };
    static const reel_page_t pages[] = {
        REEL_DISPLAY, REEL_CHARGER, REEL_AUDIO, REEL_TF, REEL_USB_DEVICE,
        REEL_WIFI, REEL_CVBS, REEL_SYSTEM
    };
    reel_ui_label(reel_ui.screen, M + 6, 32, 235, "Evlers Reel", &lv_font_montserrat_24, INK);
    if (reel_ui.port.simulated) {
        lv_obj_t *badge = reel_ui_box(reel_ui.screen, 332, 29, 126, 35, SOFT, 17);
        reel_ui_center(reel_ui_label(badge, 0, 0, 110, "模拟数据", &reel_font_body, MUTED));
    }
    reel_ui_label(reel_ui.screen, M + 6, 95, CW, "硬件测试", &reel_font_title, INK);
    lv_obj_t *self = reel_ui_box(reel_ui.screen, M, 157, CW, 87, SOFT, 19);
    lv_obj_t *circle = reel_ui_box(self, 17, 20, 46, 46, CARD, 23);
    reel_ui_center(reel_ui_label(circle, 0, 0, 40, LV_SYMBOL_OK, &lv_font_montserrat_18, ACCENT));
    reel_ui_label(self, 82, 28, 255, "设备自检", &reel_font_title, INK);
    reel_ui_label(self, CW - 46, 32, 30, LV_SYMBOL_RIGHT, &lv_font_montserrat_18, ACCENT);
    reel_ui_make_button(self, reel_ui_navigate, REEL_SELF);

    int width = (CW - 12) / 2;
    for (unsigned i = 0; i < sizeof(pages) / sizeof(pages[0]); ++i) {
        lv_obj_t *tile = reel_ui_box(reel_ui.screen, M + (int)(i % 2) * (width + 12),
                             268 + (int)(i / 2) * 114, width, 100, CARD, 18);
        lv_obj_t *icon = reel_ui_box(tile, 15, 29, 42, 42, SOFT, 21);
        reel_ui_center(reel_ui_label(icon, 0, 0, 36, icons[i], &lv_font_montserrat_18, ACCENT));
        reel_ui_label(tile, 68, 36, width - 75, names[i], &reel_font_body, INK);
        reel_ui_make_button(tile, reel_ui_navigate, pages[i]);
    }
}

void reel_ui_show_self_test(void)
{
    static const char *const names[REEL_SELF_COUNT] = {
        "显示与背光", "触摸控制器", "充电器与电量计", "TF 卡", "SPI NOR"
    };
    reel_ui_header("设备自检");
    lv_obj_t *status = reel_ui_box(reel_ui.screen, M, 86, CW, 249, CARD, 21);
    reel_ui.meter = lv_arc_create(status);
    lv_obj_set_size(reel_ui.meter, 151, 151);
    lv_obj_align(reel_ui.meter, LV_ALIGN_TOP_MID, 0, 22);
    lv_arc_set_bg_angles(reel_ui.meter, 0, 360);
    lv_arc_set_rotation(reel_ui.meter, 270);
    lv_arc_set_range(reel_ui.meter, 0, REEL_SELF_COUNT);
    lv_obj_remove_style(reel_ui.meter, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(reel_ui.meter, false);
    lv_obj_set_click_focusable(reel_ui.meter, false);
    lv_obj_set_style_arc_color(reel_ui.meter, reel_ui_color(SOFT), 0);
    lv_obj_set_style_arc_color(reel_ui.meter, reel_ui_color(ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(reel_ui.meter, 10, 0);
    lv_obj_set_style_arc_width(reel_ui.meter, 10, LV_PART_INDICATOR);
    reel_ui.count = reel_ui_label(status, 0, 80, CW, "0 / 5", &lv_font_montserrat_24, INK);
    lv_obj_set_style_text_align(reel_ui.count, LV_TEXT_ALIGN_CENTER, 0);
    reel_ui.detail = reel_ui_label(status, 0, 182, CW, "正在检查设备", &reel_font_body, MUTED);
    lv_obj_set_style_text_align(reel_ui.detail, LV_TEXT_ALIGN_CENTER, 0);
    for (unsigned i = 0; i < REEL_SELF_COUNT; ++i) {
        lv_obj_t *item = reel_ui_box(reel_ui.screen, M, 354 + (int)i * 58, CW, 52, CARD, 12);
        reel_ui_label(item, 16, 13, 265, names[i], &reel_font_body, INK);
        reel_ui.checks[i] = reel_ui_label(item, 270, 13, CW - 287, "待测试", &reel_font_body, MUTED);
        lv_obj_set_style_text_align(reel_ui.checks[i], LV_TEXT_ALIGN_RIGHT, 0);
    }
    reel_ui.feedback = reel_ui_label(status, 14, 215, CW - 28, "", &reel_font_body, MUTED);
    lv_obj_set_style_text_align(reel_ui.feedback, LV_TEXT_ALIGN_CENTER, 0);
    reel_ui_footer("重新自检", REEL_START);
    reel_ui_button(reel_ui.screen, M, 643, CW, 45, "停止自检", false, reel_ui_request, reel_ui_binding(REEL_STOP, 0));
}

void reel_ui_show_system(void)
{
    static const char *const names[] = { "UART2 回环", "TWI0 设备识别", "DMA 内存校验", "GPIO 测试点" };
    static const char *const icons[] = { LV_SYMBOL_LOOP, LV_SYMBOL_LIST, LV_SYMBOL_COPY, LV_SYMBOL_SETTINGS };
    reel_ui_header("系统与接口");
    reel_ui_hero(92, 151, LV_SYMBOL_SETTINGS, "系统", false);
    for (unsigned i = 0; i < 4; ++i) {
        reel_ui_leading_row(reel_ui.screen, 280 + (int)i * 84, 69, i == 0 && !reel_ui.port.simulated ? "UART2 配置" : names[i], icons[i],
                    reel_ui_request, reel_ui_binding(REEL_INTERFACE_TEST, i));
    }
    reel_ui_footer("运行接口自检", REEL_START);
}
