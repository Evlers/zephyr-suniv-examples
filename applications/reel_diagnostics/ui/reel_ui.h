/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui.h.
 */

#ifndef REEL_UI_H
#define REEL_UI_H

#include <stdbool.h>
#include <stdint.h>
#include <lvgl.h>

typedef enum {
    REEL_HOME, REEL_SELF, REEL_DISPLAY, REEL_TOUCH, REEL_CHARGER, REEL_GAUGE,
    REEL_AUDIO, REEL_TF, REEL_NOR, REEL_USB_DEVICE, REEL_USB_HOST,
    REEL_WIFI, REEL_CVBS, REEL_CSI, REEL_SYSTEM, REEL_RAILS, REEL_PAGE_COUNT
} reel_page_t;

typedef enum {
    REEL_IDLE, REEL_RUNNING, REEL_PASS, REEL_FAIL, REEL_NO_DEVICE, REEL_UNSUPPORTED,
    REEL_SKIPPED, REEL_CHECK_COUNT
} reel_result_t;

typedef enum {
    REEL_START, REEL_STOP, REEL_REFRESH, REEL_BACKLIGHT, REEL_AUDIO_LEVEL,
    REEL_AUDIO_LOOP, REEL_TF_WRITE, REEL_HOST_FILES, REEL_CHARGER_FAULT,
    REEL_CHARGER_OTG, REEL_USB_OTG, REEL_GAUGE_ALERT, REEL_VIDEO_INPUT, REEL_CSI_CAPTURE,
    REEL_WIFI_SCAN, REEL_INTERFACE_TEST, REEL_FULL_PATTERN, REEL_WIFI_DISCONNECT,
    REEL_USB_SELECT_MEDIA, REEL_USB_SHARE
} reel_action_t;

#define REEL_FIELD_COUNT 8
#define REEL_SELF_COUNT 5
#define REEL_WIFI_SSID_SIZE 33
#define REEL_WIFI_NETWORK_LIMIT 12

typedef enum {
    REEL_WIFI_OPEN, REEL_WIFI_WPA2, REEL_WIFI_WPA3, REEL_WIFI_AUTH_UNSUPPORTED
} reel_wifi_auth_t;

typedef enum {
    REEL_WIFI_DISCONNECTED, REEL_WIFI_CONNECTING, REEL_WIFI_CONNECTED,
    REEL_WIFI_JOIN_FAILED
} reel_wifi_link_t;

typedef struct {
    char ssid[REEL_WIFI_SSID_SIZE];
    reel_wifi_auth_t auth;
    int16_t rssi;
} reel_wifi_network_t;

typedef struct {
    /* UTF-8 strings are borrowed for the duration of a read and copied by the UI. */
    const char *headline;
    const char *detail;
    const char *badge;
    const char *fields[REEL_FIELD_COUNT];
    const char *feedback;
    reel_result_t result;
    reel_result_t checks[REEL_SELF_COUNT];
    uint8_t level;
    uint8_t control_level;
    bool enabled;
    bool otg_power;
    bool otg_power_valid;
    bool otg_external;
    bool usb_tf_selected;
    bool usb_sharing;
    bool usb_host_access;
    uint32_t disabled_actions;
    /* Borrowed alongside the view strings, ordered for display by the backend. */
    const reel_wifi_network_t *networks;
    uint8_t network_count;
    reel_wifi_link_t wifi_link;
    const char *wifi_ssid;
    const char *wifi_address;
} reel_view_t;

typedef struct {
    void *context;
    void (*read)(void *context, reel_page_t page, reel_view_t *view);
    void (*action)(void *context, reel_page_t page, reel_action_t action, int32_t value);
    bool simulated;
    /* Copy the selected network and credentials before returning if needed asynchronously. */
    void (*wifi_join)(void *context, const reel_wifi_network_t *network, const char *password);
} reel_ui_port_t;

/* Create on the display's LVGL thread. One instance, 480 x 800 logical pixels. */
void reel_ui_init(const reel_ui_port_t *port);
void reel_ui_open(reel_page_t page);
reel_page_t reel_ui_page(void);

#endif
