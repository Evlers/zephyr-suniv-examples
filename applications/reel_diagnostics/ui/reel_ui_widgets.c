/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui_widgets.c.
 */

#include "reel_ui_private.h"

#include <stdio.h>
#include <string.h>

lv_color_t reel_ui_color(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

lv_obj_t *reel_ui_box(lv_obj_t *parent, int x, int y, int width, int height,
                    uint32_t fill, int radius)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_bg_color(obj, reel_ui_color(fill), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    return obj;
}

lv_obj_t *reel_ui_label(lv_obj_t *parent, int x, int y, int width, const char *text,
                       const lv_font_t *font, uint32_t rgb)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, width);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, reel_ui_color(rgb), 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_label_set_text(obj, text);
    return obj;
}

void reel_ui_set_text(lv_obj_t *obj, const char *text)
{
    if (obj && strcmp(lv_label_get_text(obj), text ? text : "—") != 0) {
        lv_label_set_text(obj, text ? text : "—");
    }
}

void reel_ui_center(lv_obj_t *obj)
{
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(obj, LV_ALIGN_CENTER, 0, 0);
}

void reel_ui_make_button(lv_obj_t *obj, lv_event_cb_t event, uintptr_t data)
{
    lv_obj_set_clickable(obj, true);
    lv_obj_set_click_focusable(obj, true);
    lv_obj_set_style_opa(obj, LV_OPA_80, LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(obj, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(obj, reel_ui_color(ACCENT), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_opa(obj, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_add_event_cb(obj, event, LV_EVENT_CLICKED, (void *)data);
    if (event == reel_ui_request && reel_ui.control_count < sizeof(reel_ui.controls) / sizeof(reel_ui.controls[0])) {
        reel_ui.controls[reel_ui.control_count].obj = obj;
        reel_ui.controls[reel_ui.control_count++].action = (reel_action_t)(data & 0xff);
    }
    lv_group_t *group = lv_group_get_default();
    if (group) {
        lv_group_add_obj(group, obj);
    }
}

lv_obj_t *reel_ui_button(lv_obj_t *parent, int x, int y, int width, int height,
                        const char *text, bool strong, lv_event_cb_t event, uintptr_t data)
{
    lv_obj_t *obj = reel_ui_box(parent, x, y, width, height, strong ? ACCENT : SOFT, 16);
    reel_ui_center(reel_ui_label(obj, 0, 0, width - 16, text, &reel_font_body, strong ? WHITE : INK));
    reel_ui_make_button(obj, event, data);
    return obj;
}

void reel_ui_row(int y, int height, const char *name, unsigned field)
{
    lv_obj_t *obj = reel_ui_box(reel_ui.screen, M, y, CW, height, CARD, 14);
    reel_ui_label(obj, 18, (height - 24) / 2, 175, name, &reel_font_body, INK);
    reel_ui.fields[field] = reel_ui_label(obj, 179, (height - 24) / 2, CW - 197, "—",
                             &reel_font_body, INK);
    lv_obj_set_style_text_align(reel_ui.fields[field], LV_TEXT_ALIGN_RIGHT, 0);
}

void reel_ui_leading_row(lv_obj_t *parent, int y, int height, const char *name,
                        const char *glyph, lv_event_cb_t event, uintptr_t data)
{
    lv_obj_t *obj = reel_ui_box(parent, M, y, CW, height, CARD, 16);
    reel_ui_label(obj, 16, (height - 24) / 2, 32, glyph, &lv_font_montserrat_18, ACCENT);
    reel_ui_label(obj, 56, (height - 24) / 2, CW - 101, name, &reel_font_body, INK);
    reel_ui_label(obj, CW - 38, (height - 24) / 2, 24, LV_SYMBOL_RIGHT, &lv_font_montserrat_14, MUTED);
    reel_ui_make_button(obj, event, data);
}

void reel_ui_header(const char *title)
{
    static const lv_point_precise_t arrow[] = { {9, 0}, {0, 8}, {9, 16} };
    lv_obj_t *back = reel_ui_box(reel_ui.screen, M, 12, 56, 54, CARD, 16);
    lv_obj_t *line = lv_line_create(back);
    lv_line_set_points(line, arrow, sizeof(arrow) / sizeof(arrow[0]));
    lv_obj_set_style_line_color(line, reel_ui_color(INK), 0);
    lv_obj_set_style_line_width(line, 3, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_set_pos(line, 22, 18);
    reel_ui_make_button(back, reel_ui_navigate, REEL_HOME);
    lv_obj_t *heading = reel_ui_label(reel_ui.screen, 85, 23, W - 170, title, &reel_font_title, INK);
    lv_obj_set_style_text_align(heading, LV_TEXT_ALIGN_CENTER, 0);
}

void reel_ui_tabs(const char *left, reel_page_t left_page, const char *right, reel_page_t right_page)
{
    int width = (CW - 12) / 2;
    reel_ui_button(reel_ui.screen, M, 80, width, 54, left, reel_ui.page == left_page, reel_ui_navigate, left_page);
    reel_ui_button(reel_ui.screen, M + width + 12, 80, width, 54, right, reel_ui.page == right_page,
           reel_ui_navigate, right_page);
}

lv_obj_t *reel_ui_hero(int y, int height, const char *glyph, const char *caption, bool number)
{
    lv_obj_t *obj = reel_ui_box(reel_ui.screen, M, y, CW, height, CARD, 21);
    lv_obj_t *badge = reel_ui_box(obj, 21, 28, 62, 62, SOFT, 31);
    reel_ui_center(reel_ui_label(badge, 0, 0, 54, glyph, &lv_font_montserrat_24, ACCENT));
    reel_ui_label(obj, 106, 19, CW - 124, caption, &reel_font_body, MUTED);
    reel_ui.hero = reel_ui_label(obj, 106, 49, CW - 124, "—",
                    number ? &lv_font_montserrat_48 : &reel_font_title, INK);
    reel_ui.detail = reel_ui_label(obj, 106, number ? 108 : 91, CW - 124, "—", &reel_font_body, MUTED);
    return obj;
}

void reel_ui_footer(const char *text, reel_action_t action)
{
    if (!reel_ui.feedback) {
        reel_ui.feedback = reel_ui_label(reel_ui.screen, M + 2, 670, CW - 4, "", &reel_font_body, MUTED);
    }
    reel_ui.primary = reel_ui_button(reel_ui.screen, M, 708, CW, 66, text, true, reel_ui_request, reel_ui_binding(action, 0));
}

lv_obj_t *reel_ui_bar(lv_obj_t *parent, int x, int y, int width, int height)
{
    lv_obj_t *obj = lv_bar_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_bar_set_range(obj, 0, 100);
    lv_obj_set_style_bg_color(obj, reel_ui_color(SOFT), 0);
    lv_obj_set_style_bg_color(obj, reel_ui_color(ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    return obj;
}

static void change_level(lv_event_t *event)
{
    int32_t value = lv_slider_get_value(lv_event_get_target(event));
    reel_ui.port.action(reel_ui.port.context, reel_ui.page,
                   reel_ui.page == REEL_AUDIO ? REEL_AUDIO_LEVEL : REEL_BACKLIGHT, value);
}

void reel_ui_slider(int y, const char *name, int32_t initial)
{
    lv_obj_t *obj = reel_ui_box(reel_ui.screen, M, y, CW, 112, CARD, 18);
    reel_ui_label(obj, 18, 14, 180, name, &reel_font_body, INK);
    reel_ui.slider_value = reel_ui_label(obj, 220, 14, CW - 239, "", &reel_font_body, INK);
    lv_obj_set_style_text_align(reel_ui.slider_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *s = lv_slider_create(obj);
    reel_ui.slider = s;
    lv_obj_set_pos(s, 28, 67);
    lv_obj_set_size(s, CW - 56, 10);
    lv_slider_set_range(s, 0, 100);
    lv_slider_set_value(s, initial, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, reel_ui_color(SOFT), 0);
    lv_obj_set_style_bg_color(s, reel_ui_color(ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, reel_ui_color(PAPER), LV_PART_KNOB);
    lv_obj_set_style_border_width(s, 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(s, reel_ui_color(ACCENT), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 9, LV_PART_KNOB);
    lv_obj_add_event_cb(s, change_level, LV_EVENT_VALUE_CHANGED, NULL);
}

void reel_ui_enable_obj(lv_obj_t *obj, bool enabled)
{
    if (enabled) {
        lv_obj_remove_state(obj, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(obj, LV_STATE_DISABLED);
    }
}
