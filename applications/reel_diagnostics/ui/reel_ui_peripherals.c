/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics UI: reel_ui_peripherals.c.
 */

#include "reel_ui_private.h"

static uint8_t video_input;

void reel_ui_show_power(void)
{
    static const char *const names[] = { "BQ24259", "电量计", "电源轨" };
    static const reel_page_t pages[] = { REEL_CHARGER, REEL_GAUGE, REEL_RAILS };
    bool gauge = reel_ui.page == REEL_GAUGE;
    bool rails = reel_ui.page == REEL_RAILS;
    int tab_width = (CW - 16) / 3;

    reel_ui_header("电源");
    for (unsigned i = 0; i < sizeof(pages) / sizeof(pages[0]); ++i) {
        reel_ui_button(reel_ui.screen, M + (int)i * (tab_width + 8), 80, tab_width, 54, names[i],
               reel_ui.page == pages[i], reel_ui_navigate, pages[i]);
    }
    lv_obj_t *power_card = reel_ui_hero(150, gauge ? 176 : 134,
                                gauge ? LV_SYMBOL_BATTERY_3 : LV_SYMBOL_CHARGE,
                                gauge ? "MAX17055" : rails ? "EA3056" : "BQ24259", gauge);
    if (!rails) {
        reel_ui.badge = reel_ui_label(power_card, CW - 168, 19, 150, "", &reel_font_body, MUTED);
        lv_obj_set_style_text_align(reel_ui.badge, LV_TEXT_ALIGN_RIGHT, 0);
    }
    if (gauge) {
        static const char *const fields[] = {
            "电压", "平均电流", "温度", "剩余容量", "电池在位", "预计剩余时间"
        };
        int half = (CW - 12) / 2;

        reel_ui.meter = reel_ui_bar(reel_ui.screen, M + 22, 303, CW - 44, 9);
        for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
            lv_obj_t *card = reel_ui_box(reel_ui.screen, M + (int)(i % 2) * (half + 12),
                                 342 + (int)(i / 2) * 84, half, 76, CARD, 16);
            reel_ui_label(card, 14, 7, half - 28, fields[i], &reel_font_body, MUTED);
            reel_ui.fields[i] = reel_ui_label(card, 14, 36, half - 28, "—", &reel_font_body, INK);
        }
        reel_ui_leading_row(reel_ui.screen, 605, 48, "查看告警", LV_SYMBOL_BELL,
                    reel_ui_request, reel_ui_binding(REEL_GAUGE_ALERT, 0));
        reel_ui_footer("刷新读数", REEL_REFRESH);
    } else if (rails) {
        reel_ui_row(316, 58, "DCDC1", 0);
        reel_ui_row(385, 58, "DCDC2", 1);
        reel_ui_row(454, 58, "DCDC3", 2);
        reel_ui_row(523, 58, "LDO", 3);
        reel_ui_footer("刷新电源轨", REEL_REFRESH);
    } else {
        static const char *const fields[] = {
            "快充电流", "充电目标", "预充 / 终止", "输入限制",
            "最小系统电压", "OTG 输出", "电源路径", "锁存 / 当前故障"
        };
        for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
            reel_ui_row(294 + (int)i * 39, 36, fields[i], i);
        }
        reel_ui_button(reel_ui.screen, M, 616, 212, 46, "读取故障", false,
               reel_ui_request, reel_ui_binding(REEL_CHARGER_FAULT, 0));
        reel_ui_button(reel_ui.screen, M + 224, 616, 212, 46, "OTG 测试", false,
               reel_ui_request, reel_ui_binding(REEL_CHARGER_OTG, 0));
        reel_ui_footer("刷新状态", REEL_REFRESH);
        lv_obj_set_y(reel_ui.feedback, 665);
        lv_label_set_long_mode(reel_ui.feedback, LV_LABEL_LONG_WRAP);
        lv_obj_set_y(reel_ui.primary, 724);
        lv_obj_set_height(reel_ui.primary, 50);
    }
}

void reel_ui_show_audio(void)
{
    reel_view_t v = {0};
    reel_ui.port.read(reel_ui.port.context, reel_ui.page, &v);
    reel_ui_header("音频");
    reel_ui_hero(92, 176, LV_SYMBOL_AUDIO, reel_ui.port.simulated ? "麦克风电平" : "麦克风和扬声器", reel_ui.port.simulated);
    reel_ui.meter = reel_ui_bar(reel_ui.screen, M + 20, 232, CW - 40, 13);
    reel_ui_leading_row(reel_ui.screen, 300, 65, "麦克风回环", LV_SYMBOL_LOOP, reel_ui_request, reel_ui_binding(REEL_AUDIO_LOOP, 0));
    reel_ui_leading_row(reel_ui.screen, 378, 65, "停止音频测试", LV_SYMBOL_STOP, reel_ui_request, reel_ui_binding(REEL_STOP, 0));
    reel_ui_slider(482, "音量", v.control_level);
    reel_ui_footer("开始试音", REEL_START);
}

void reel_ui_show_storage(void)
{
    bool flash = reel_ui.page == REEL_NOR;
    reel_ui_header("存储");
    reel_ui_tabs("TF 卡", REEL_TF, "SPI NOR", REEL_NOR);
    reel_ui_hero(155, 151, flash ? LV_SYMBOL_DRIVE : LV_SYMBOL_SD_CARD,
         flash ? "SPI NOR" : "TF 卡", false);
    reel_ui_row(343, 55, reel_ui.port.simulated ? (flash ? "JEDEC ID" : "文件系统") :
        (flash ? "擦除块" : "扇区大小"), 0);
    reel_ui_row(410, 55, flash ? "芯片容量" : "可用容量", 1);
    reel_ui_row(477, 55, reel_ui.port.simulated ? "读取速度" : (flash ? "擦除块数" : "扇区数"), 2);
    reel_ui_row(544, 55, "校验结果", 3);
    if (!flash && reel_ui.port.simulated) {
        reel_ui_button(reel_ui.screen, M, 611, CW, 50, "测试文件读写", false, reel_ui_request, reel_ui_binding(REEL_TF_WRITE, 0));
    }
    reel_ui_footer("运行读取校验", REEL_START);
}

void reel_ui_show_usb(void)
{
    bool host = reel_ui.page == REEL_USB_HOST;
    reel_view_t v = {0};
    reel_ui_header("USB");
    reel_ui_tabs("设备", REEL_USB_DEVICE, "主机", REEL_USB_HOST);
    reel_ui_hero(155, 153, LV_SYMBOL_USB, host ? "主机模式" : "设备模式", false);
    reel_ui_row(344, 56, reel_ui.port.simulated ? (host ? "设备类型" : "枚举状态") : "控制器", 0);
    reel_ui_row(411, 56, reel_ui.port.simulated ? (host ? "文件系统" : "接口") : "编译模式", 1);
    reel_ui_row(478, 56, reel_ui.port.simulated ? (host ? "可用容量" : "串口回环") : (host ? "设备容量" : "回环字节"), 2);
    if (host && !reel_ui.port.simulated) {
        reel_ui.port.read(reel_ui.port.context, reel_ui.page, &v);
        reel_ui_row(545, 56, "OTG 供电", 3);
        const char *label = !v.otg_power_valid ? "OTG 状态不可用" :
                            v.otg_power ? "关闭 OTG 供电" :
                            v.otg_external ? "外部 VBUS 供电" : "开启 OTG 供电";
        lv_obj_t *otg = reel_ui_button(reel_ui.screen, M, 611, CW, 50, label, false,
               reel_ui_request, reel_ui_binding(REEL_USB_OTG, 0));

        reel_ui.otg_button_label = lv_obj_get_child(otg, 0);
    }
    if (host && reel_ui.port.simulated) {
        reel_ui_leading_row(reel_ui.screen, 564, 60, "浏览文件", LV_SYMBOL_DIRECTORY,
                    reel_ui_request, reel_ui_binding(REEL_HOST_FILES, 0));
    }
    reel_ui_footer(reel_ui.port.simulated ? (host ? "运行读取校验" : "启动回环") : (host ? "读取 U 盘首块" : "检查串口回环"), REEL_START);
}

static void video_channel(lv_event_t *event)
{
    video_input = (uint8_t)(uintptr_t)lv_event_get_user_data(event);
    reel_ui.port.action(reel_ui.port.context, reel_ui.page, REEL_VIDEO_INPUT, video_input);
    reel_ui_open(REEL_CVBS);
}

void reel_ui_show_video(void)
{
    bool csi = reel_ui.page == REEL_CSI;
    reel_ui_header("视频输入");
    reel_ui_tabs("CVBS", REEL_CVBS, "CSI", REEL_CSI);
    if (!csi && reel_ui.port.simulated) {
        reel_ui_button(reel_ui.screen, M, 149, 212, 49, "CVBS 0", video_input == 0, video_channel, 0);
        reel_ui_button(reel_ui.screen, M + 224, 149, 212, 49, "CVBS 1", video_input == 1, video_channel, 1);
    }
    int top = csi || !reel_ui.port.simulated ? 154 : 216;
    lv_obj_t *preview = reel_ui_box(reel_ui.screen, M, top, CW, csi ? 250 : 208, CARD, 21);
    lv_obj_t *icon = reel_ui_label(preview, 0, 57, CW, LV_SYMBOL_VIDEO, &lv_font_montserrat_48, ACCENT);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
    reel_ui.hero = reel_ui_label(preview, 0, 134, CW, "—", &reel_font_title, INK);
    lv_obj_set_style_text_align(reel_ui.hero, LV_TEXT_ALIGN_CENTER, 0);
    reel_ui_row(447, 49, csi ? "摄像头" : "信号制式", 0);
    reel_ui_row(504, 49, csi ? "分辨率" : "锁定状态", 1);
    if (csi) {
        reel_ui_row(561, 49, "帧率", 2);
        reel_ui.capture = reel_ui_button(reel_ui.screen, M, 617, CW, 46, "采集一帧", false,
               reel_ui_request, reel_ui_binding(REEL_CSI_CAPTURE, 0));
    }
    reel_ui_footer(csi ? "检查摄像头" : "开始预览", REEL_START);
}
