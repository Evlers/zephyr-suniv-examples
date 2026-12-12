/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui_private.h.
 */

#ifndef REEL_UI_PRIVATE_H
#define REEL_UI_PRIVATE_H

#include "reel_ui.h"
#include "reel_fonts.h"

enum { W = 480, H = 800, M = 22, CW = W - 2 * M };
enum {
    PAPER = 0xf8f8fb, CARD = 0xeeeef6, SOFT = 0xe7e4f2, INK = 0x1b1f31,
    MUTED = 0x595972, LINE = 0xdcd9e9, ACCENT = 0x534b83, WHITE = 0xffffff,
    GREEN = 0x236452, AMBER = 0x83571d, RED = 0x983f5b
};

struct reel_ui_state {
    reel_ui_port_t port;
    reel_page_t page;
    lv_obj_t *screen, *hero, *detail, *feedback, *meter, *count, *primary, *capture, *slider_value;
    lv_obj_t *fields[REEL_FIELD_COUNT], *checks[REEL_SELF_COUNT], *badge;
    lv_obj_t *slider;
    lv_obj_t *otg_button_label;
    lv_obj_t *usb_media_buttons[2], *usb_share_label, *usb_guide;
    struct { lv_obj_t *obj; reel_action_t action; } controls[8];
    unsigned control_count;
    bool route_pending;
};

/* Owned by the LVGL thread. Page-specific objects stay in their page source. */
extern struct reel_ui_state reel_ui;

lv_color_t reel_ui_color(uint32_t rgb);
lv_obj_t *reel_ui_box(lv_obj_t *parent, int x, int y, int width, int height,
                     uint32_t fill, int radius);
lv_obj_t *reel_ui_label(lv_obj_t *parent, int x, int y, int width, const char *text,
                       const lv_font_t *font, uint32_t rgb);
void reel_ui_set_text(lv_obj_t *obj, const char *text);
void reel_ui_center(lv_obj_t *obj);
void reel_ui_make_button(lv_obj_t *obj, lv_event_cb_t event, uintptr_t data);
lv_obj_t *reel_ui_button(lv_obj_t *parent, int x, int y, int width, int height,
                        const char *text, bool strong, lv_event_cb_t event, uintptr_t data);
void reel_ui_row(int y, int height, const char *name, unsigned field);
void reel_ui_leading_row(lv_obj_t *parent, int y, int height, const char *name,
                         const char *glyph, lv_event_cb_t event, uintptr_t data);
void reel_ui_header(const char *title);
void reel_ui_tabs(const char *left, reel_page_t left_page, const char *right, reel_page_t right_page);
lv_obj_t *reel_ui_hero(int y, int height, const char *glyph, const char *caption, bool number);
void reel_ui_footer(const char *text, reel_action_t action);
lv_obj_t *reel_ui_bar(lv_obj_t *parent, int x, int y, int width, int height);
void reel_ui_enable_obj(lv_obj_t *obj, bool enabled);
void reel_ui_slider(int y, const char *name, int32_t initial);

uintptr_t reel_ui_binding(reel_action_t action, unsigned value);
void reel_ui_request(lv_event_t *event);
void reel_ui_navigate(lv_event_t *event);

void reel_ui_show_home(void);
void reel_ui_show_self_test(void);
void reel_ui_show_display(void);
void reel_ui_show_touch(void);
void reel_ui_show_power(void);
void reel_ui_show_audio(void);
void reel_ui_show_storage(void);
void reel_ui_show_usb(void);
void reel_ui_update_usb_device(const reel_view_t *view);
void reel_ui_show_wifi(void);
void reel_ui_show_video(void);
void reel_ui_show_system(void);
void reel_ui_update_wifi(const reel_view_t *view);
void reel_ui_reset_wifi(void);

#endif
