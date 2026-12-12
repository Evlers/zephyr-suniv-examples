/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: reel_ui_snapshot.c.
 */


#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "reel_backend.h"
#include "reel_ui_zephyr_private.h"

/* The numeric hero uses the Montserrat 48 font, so put status text in detail. */
static void sample_gauge(struct ui_snapshot *v)
{
	struct reel_fg_info info;
	int ret = reel_fg_get_info(&info);

	v->enabled = true;
	v->level = 0;
	v->badge[0] = '\0';
	memset(v->fields, 0, sizeof(v->fields));
	strcpy(v->headline, "--");
	if (ret != 0) {
		strcpy(v->detail, "读取失败");
		return;
	}
	if (info.die_temperature_valid) {
		int32_t tenths = info.die_temperature_mc / 100;
		unsigned magnitude = (unsigned)(tenths < 0 ? -tenths : tenths);

		snprintf(v->badge, sizeof(v->badge), "芯温 %s%u.%u°C", tenths < 0 ? "-" : "",
			 magnitude / 10U, magnitude % 10U);
	}
	strcpy(v->fields[4], info.present ? "在位" : "未连接");
	if (!info.present) {
		strcpy(v->detail, "未接电池");
		return;
	}
	bool valid = info.data_ready && !info.por;
	strcpy(v->detail, valid ? "电池电量" : "正在等待电量估算");
	if (valid) {
		v->level = info.relative_soc_pct;
		snprintf(v->headline, sizeof(v->headline), "%u%%", v->level);
		snprintf(v->fields[3], sizeof(v->fields[3]), "%u mAh",
			 info.remaining_capacity_uah / 1000U);
	}
	if (!info.data_ready) {
		return;
	}
	snprintf(v->fields[0], sizeof(v->fields[0]), "%ld mV", (long)info.voltage_uv / 1000);
	snprintf(v->fields[1], sizeof(v->fields[1]), "%ld mA", (long)info.avg_current_ua / 1000);
	int32_t temp_deci = info.temperature_mc / 100;
	uint32_t temp_abs = (uint32_t)(temp_deci < 0 ? -temp_deci : temp_deci);
	snprintf(v->fields[2], sizeof(v->fields[2]), "%s%u.%u °C · %s", temp_deci < 0 ? "-" : "",
		 temp_abs / 10U, temp_abs % 10U, info.external_thermistor ? "NTC" : "芯片");
	bool discharging = info.avg_current_ua < -10000;
	bool charging = info.avg_current_ua > 10000;
	if (valid && ((discharging && info.runtime_to_empty_valid) ||
		      (charging && info.runtime_to_full_valid))) {
		uint32_t minutes = discharging ? info.runtime_to_empty_min : info.runtime_to_full_min;

		snprintf(v->fields[5], sizeof(v->fields[5]), "%u:%02u %s", minutes / 60U,
			 minutes % 60U, discharging ? "至耗尽" : "至充满");
	}
}

static void sample_charger(struct ui_snapshot *v)
{
	static const char *const states[] = {
		"电池供电", "充电中", "未充电", "充电完成", "状态未知",
	};
	static const char *const online[] = {
		"无外部输入", "外部电源", "可编程电源", "状态未知",
	};
	struct reel_charger_info info;
	int ret = reel_charger_get_info(&info);

	v->enabled = true;
	v->disabled = ret || IS_ENABLED(CONFIG_CHARGER_BQ24259_READ_ONLY) ?
		      ACTION_BIT(REEL_CHARGER_OTG) | ACTION_BIT(REEL_CHARGER_FAULT) : 0U;
	v->badge[0] = '\0';
	memset(v->fields, 0, sizeof(v->fields));
	if (ret != 0) {
		strcpy(v->headline, "读取失败");
		strcpy(v->detail, "BQ24259 暂不可用");
		return;
	}
	strcpy(v->headline, states[info.state]);
	snprintf(v->detail, sizeof(v->detail), "%s%s", online[info.online],
		 info.otg_enabled ? " · OTG 输出" : "");
	strcpy(v->badge, info.batfet_valid ? (info.batfet_enabled ? "BATFET 开" : "BATFET 关") : "");
	snprintf(v->fields[0], sizeof(v->fields[0]), "%u mA", info.const_charge_current_ua / 1000U);
	snprintf(v->fields[1], sizeof(v->fields[1]), "%u mV", info.const_charge_voltage_uv / 1000U);
	snprintf(v->fields[2], sizeof(v->fields[2]), "%u / %u mA", info.precharge_current_ua / 1000U,
		 info.charge_term_current_ua / 1000U);
	if (info.input_voltage_limit_valid && info.input_current_limit_valid) {
		snprintf(v->fields[3], sizeof(v->fields[3]), "%u mV / %u mA",
			 info.input_voltage_limit_uv / 1000U, info.input_current_limit_ua / 1000U);
	}
	snprintf(v->fields[4], sizeof(v->fields[4]), "%u mV", info.sys_uv / 1000U);
	snprintf(v->fields[5], sizeof(v->fields[5]), "%u mV · %s", info.boost_uv / 1000U,
		 info.otg_enabled ? "开启" : "关闭");
	snprintf(v->fields[6], sizeof(v->fields[6]), "%s",
		 info.batfet_valid ? (info.batfet_enabled ? "开" : "关") : "—");
	if (info.fault_valid) {
		snprintf(v->fields[7], sizeof(v->fields[7]), "0x%02X / 0x%02X", info.latched_fault,
			 info.current_fault);
	}
}

int reel_ui_sample_power_rails(struct ui_snapshot *v)
{
	struct reel_power_rail rails[REEL_POWER_RAIL_COUNT];
	int ret = reel_ea3056_get_rails(rails);

	v->enabled = true;
	strcpy(v->headline, ret ? "读取失败" : "系统电源轨");
	strcpy(v->detail, "I2C0 · 0x35 · 设定值");
	memset(v->fields, 0, sizeof(v->fields));
	if (ret == 0) {
		for (unsigned i = 0; i < REEL_POWER_RAIL_COUNT; ++i) {
			snprintf(v->fields[i], sizeof(v->fields[i]), "%u mV · %s", rails[i].nominal_mv,
				 rails[i].enable_requested ? "允许" : "禁用");
		}
	}
	return ret;
}

static void sample_storage(reel_page_t page, struct ui_snapshot *v)
{
	bool tf = page == REEL_TF;
	struct reel_storage_info info;
	int ret = tf ? reel_tf_get_info(&info) : reel_nor_get_info(&info);

	v->enabled = ret != -ENOTSUP;
	memset(v->fields, 0, sizeof(v->fields));
	strcpy(v->detail, tf ? "SDHC0 · 只读检查" : "SPI0 · 只读检查");
	if (ret != 0) {
		strcpy(v->headline, ret == -ENOTSUP ? "暂不可用" :
		       tf && ret == -ENODEV ? "未插卡" : "读取失败");
		return;
	}
	strcpy(v->headline, tf ? "已插入" : "SPI NOR");
	snprintf(v->fields[0], sizeof(v->fields[0]), "%u B", info.sector_size);
	uint32_t mib_tenths = (uint32_t)(info.size_bytes * 10U / (1024U * 1024U));
	snprintf(v->fields[1], sizeof(v->fields[1]), "%u.%u MiB", mib_tenths / 10U, mib_tenths % 10U);
	snprintf(v->fields[2], sizeof(v->fields[2]), "%u", info.sector_count);
	strcpy(v->fields[3], v->result == REEL_PASS ? "通过" : v->result == REEL_FAIL ? "失败" : "待测试");
}

static void sample_usb_device(struct ui_snapshot *v, const struct reel_usb_info *info,
                              bool selected)
{
	bool tf = info->storage_selected == REEL_USB_STORAGE_TF;

	v->usb_tf_selected = tf;
	v->usb_sharing = selected && info->storage_sharing;
	v->usb_host_access = selected && (info->storage_host || info->enumerated);
	v->disabled = 0U;
	if (!v->enabled || v->usb_host_access) {
		v->disabled |= ACTION_BIT(REEL_USB_SELECT_MEDIA);
	}
	if (!v->enabled) {
		v->disabled |= ACTION_BIT(REEL_USB_SHARE);
	}

	strcpy(v->headline, !selected ? "USB 未启用" : !info->stack_ready ? "启动失败" :
	       info->enumerated ? "已连接电脑" :
	       info->storage_sharing ? "等待连接" : "本地存储");
	strcpy(v->detail, !selected ? "需运行设备模式固件" : !info->stack_ready ? "MSC 启动失败" :
	       !info->storage_ready ? (tf ? "请检查 TF 卡" : "存储介质未就绪") :
	       info->storage_host ? "MSC · 电脑访问" : "MSC · FAT 存储");

	memset(v->fields, 0, sizeof(v->fields));
	if (!selected) {
		return;
	}

	if (info->capacity_bytes > 0U) {
		uint64_t bytes_per_unit = info->capacity_bytes >= (1ULL << 30) ?
					  (1ULL << 30) : (1ULL << 20);
		uint64_t tenths = info->capacity_bytes * 10U / bytes_per_unit;

		snprintf(v->fields[1], sizeof(v->fields[1]), "%llu.%llu %s",
			 (unsigned long long)(tenths / 10U),
			 (unsigned long long)(tenths % 10U),
			 bytes_per_unit == (1ULL << 30) ? "GiB" : "MiB");
	}
	strcpy(v->fields[2], info->storage_ready ? "就绪" : "未就绪");
	strcpy(v->fields[3], info->storage_host ?
	       (info->storage_mounted ? "正在交接" : "电脑占用") :
	       info->storage_mounted ? "本地 FAT 已挂载" : "未挂载");
}

static void sample_usb(reel_page_t page, struct ui_snapshot *v)
{
	struct reel_usb_info info = {0};
	bool host = page == REEL_USB_HOST;
	int ret = reel_usb_get_info(&info);
	bool selected = ret == 0 && info.mode == (host ? REEL_USB_MODE_HOST : REEL_USB_MODE_DEVICE);

	v->enabled = selected && info.stack_ready;
	if (!host) {
		sample_usb_device(v, &info, selected);
		return;
	}

	v->otg_power = ret == 0 && info.otg_power;
	v->otg_power_valid = ret == 0 && info.otg_power_valid;
	v->otg_external = ret == 0 && info.external_vbus;
	strcpy(v->headline, !selected ? "USB 未启用" : !info.stack_ready ? "启动失败" :
	       info.enumerated ? "已识别 U 盘" : "等待连接");
	strcpy(v->detail, selected ? "MSC · 只读检查" : "需运行对应 USB 固件");
	snprintf(v->fields[0], sizeof(v->fields[0]), "%s", selected ? info.controller : "—");
	strcpy(v->fields[1], selected ? "Host" : "—");
	snprintf(v->fields[2], sizeof(v->fields[2]), "%lu MiB",
		 (unsigned long)(info.capacity_bytes / (1024U * 1024U)));
	strcpy(v->fields[3], !v->otg_power_valid ? "—" :
	       v->otg_power ? "开" : v->otg_external ? "外部 VBUS" : "关");
}

void reel_ui_sample(reel_page_t page, struct ui_snapshot *v)
{
	switch (page) {
	case REEL_DISPLAY: {
		struct reel_display_info info;

		if (reel_display_get_info(&info) == 0) {
			v->control_level = DIV_ROUND_CLOSEST((unsigned)info.brightness * 100U, 255U);
		}
		break;
	}
	case REEL_CHARGER: sample_charger(v); break;
	case REEL_GAUGE: sample_gauge(v); break;
	case REEL_RAILS: (void)reel_ui_sample_power_rails(v); break;
	case REEL_TF:
	case REEL_NOR: sample_storage(page, v); break;
	case REEL_USB_DEVICE:
	case REEL_USB_HOST: sample_usb(page, v); break;
	case REEL_AUDIO: {
		struct reel_audio_info info;

		v->enabled = reel_audio_get_info(&info) == 0 && info.codec_ready;
		v->disabled = 0;
		if (!v->enabled) {
			v->disabled = ACTION_BIT(REEL_AUDIO_LOOP) | ACTION_BIT(REEL_AUDIO_LEVEL) |
				      ACTION_BIT(REEL_STOP);
		}
		strcpy(v->headline, !v->enabled ? "暂不可用" : info.running ? "正在试音" : "试音就绪");
		strcpy(v->detail, "440 Hz · 内置音频编解码器");
		break;
	}
	case REEL_SYSTEM:
		v->enabled = true;
		strcpy(v->headline, "F1C100s");
		strcpy(v->detail, "32 MiB 内存");
		break;
	default: break;
	}
}
