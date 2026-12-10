/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui_display.c.
 */

#include "reel_ui_private.h"

#include <stdio.h>

enum { TRACE_COUNT = 24 };

static struct {
    lv_obj_t *test_overlay;
    lv_obj_t *touch_xy;
    lv_obj_t *trace[TRACE_COUNT];
    unsigned trace_index;
    int16_t last_x, last_y;
    uint8_t pattern;
} display_ui;

static void fill_pattern(lv_obj_t *parent, int x, int y, int width, int height, unsigned pattern)
{
    static const uint32_t rainbow[] = {
        0xeb384e, 0xffa43a, 0xffea65, 0x5bdd69, 0x51d5e0, 0x4c79f0, 0x944cea, 0xd84bbe
    };
    for (unsigned i = 0; i < 8; ++i) {
        int start = (int)i * width / 8;
        int end = (int)(i + 1) * width / 8;
        uint32_t rgb = pattern == 0 ? rainbow[i] : pattern == 1 ? WHITE : i * 0x242424;
        reel_ui_box(parent, x + start, y, end - start, height, rgb, 0);
    }
}

static void pick_pattern(lv_event_t *e)
{
    display_ui.pattern = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    reel_ui_open(REEL_DISPLAY);
}

static void close_pattern(lv_event_t *e)
{
    (void)e;
    lv_obj_delete(display_ui.test_overlay);
    display_ui.test_overlay = NULL;
}

static void full_pattern(lv_event_t *e)
{
    (void)e;
    reel_ui.port.action(reel_ui.port.context, reel_ui.page, REEL_FULL_PATTERN, display_ui.pattern);
    display_ui.test_overlay = reel_ui_box(reel_ui.screen, 0, 0, W, H, INK, 0);
    fill_pattern(display_ui.test_overlay, 0, 0, W, H, display_ui.pattern);
    lv_obj_t *hint = reel_ui_box(display_ui.test_overlay, 156, 722, 168, 50, PAPER, 16);
    reel_ui_center(reel_ui_label(hint, 0, 0, 150, "轻触返回", &reel_font_body, INK));
    reel_ui_make_button(display_ui.test_overlay, close_pattern, 0);
}

void reel_ui_show_display(void)
{
    display_ui.test_overlay = NULL;
    reel_view_t v = {0};
    reel_ui.port.read(reel_ui.port.context, reel_ui.page, &v);
    reel_ui_header("显示与触摸");
    reel_ui_tabs("显示", REEL_DISPLAY, "触摸", REEL_TOUCH);
    lv_obj_t *preview = reel_ui_box(reel_ui.screen, M, 155, CW, 260, CARD, 20);
    fill_pattern(preview, 16, 18, CW - 32, 187, display_ui.pattern);
    lv_obj_t *title = reel_ui_label(preview, 0, 220, CW, "32 位色测试图", &reel_font_body, MUTED);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    reel_ui_button(reel_ui.screen, M, 435, 137, 54, "彩条", display_ui.pattern == 0, pick_pattern, 0);
    reel_ui_button(reel_ui.screen, M + 149, 435, 137, 54, "纯色", display_ui.pattern == 1, pick_pattern, 1);
    reel_ui_button(reel_ui.screen, M + 298, 435, 138, 54, "灰阶", display_ui.pattern == 2, pick_pattern, 2);
    reel_ui_slider(522, "背光", v.control_level);
    reel_ui_button(reel_ui.screen, M, 708, CW, 66, "全屏显示", true, full_pattern, 0);
}

static void touch_track(lv_event_t *event)
{
    lv_indev_t *source = lv_event_get_indev(event);
    if (!source || lv_indev_get_type(source) != LV_INDEV_TYPE_POINTER) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(source, &p);
    lv_obj_t *canvas = lv_event_get_target(event);
    lv_area_t bounds;
    lv_obj_get_coords(canvas, &bounds);
    if (p.x < bounds.x1 + 6 || p.x > bounds.x2 - 6 ||
        p.y < bounds.y1 + 6 || p.y > bounds.y2 - 6) {
        return;
    }
    char text[64];
    snprintf(text, sizeof(text), "X  %d       Y  %d", (int)p.x, (int)p.y);
    reel_ui_set_text(display_ui.touch_xy, text);
    if (p.x == display_ui.last_x && p.y == display_ui.last_y && display_ui.trace_index != 0) {
        return;
    }
    display_ui.last_x = (int16_t)p.x;
    display_ui.last_y = (int16_t)p.y;
    lv_obj_t *dot = display_ui.trace[display_ui.trace_index++ % TRACE_COUNT];
    lv_obj_set_pos(dot, p.x - bounds.x1 - 5, p.y - bounds.y1 - 5);
    lv_obj_set_hidden(dot, false);
}

static void clear_trace(lv_event_t *event)
{
    (void)event;
    for (unsigned i = 0; i < TRACE_COUNT; ++i) {
        lv_obj_set_hidden(display_ui.trace[i], true);
    }
    display_ui.trace_index = 0;
    reel_ui_set_text(display_ui.touch_xy, "等待触摸");
}

void reel_ui_show_touch(void)
{
    display_ui.trace_index = 0;
    reel_ui_header("显示与触摸");
    reel_ui_tabs("显示", REEL_DISPLAY, "触摸", REEL_TOUCH);
    lv_obj_t *canvas = reel_ui_box(reel_ui.screen, M, 156, CW, 435, SOFT, 20);
    for (int y = 33; y < 415; y += 37) {
        for (int x = 33; x < CW - 18; x += 37) {
            reel_ui_box(canvas, x, y, 2, 2, 0xb9b4d2, 1);
        }
    }
    lv_obj_set_clickable(canvas, true);
    lv_obj_add_event_cb(canvas, touch_track, LV_EVENT_PRESSING, NULL);
    for (unsigned i = 0; i < TRACE_COUNT; ++i) {
        display_ui.trace[i] = reel_ui_box(canvas, 0, 0, 10, 10, ACCENT, 5);
        lv_obj_set_hidden(display_ui.trace[i], true);
    }
    display_ui.touch_xy = reel_ui_label(reel_ui.screen, M + 8, 622, CW - 16, "等待触摸", &reel_font_body, INK);
    reel_ui_button(reel_ui.screen, M, 708, CW, 66, "清空轨迹", true, clear_trace, 0);
}
