/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: reel_ui_actions.c.
 */


#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/printk.h>

#include "reel_backend.h"
#include "reel_ui_zephyr_private.h"

static reel_result_t result_for(int ret)
{
	switch (ret) {
	case 0: return REEL_PASS;
	case -ENODEV:
	case -ENOMEDIUM: return REEL_NO_DEVICE;
	case -ENOTSUP:
	case -EROFS: return REEL_UNSUPPORTED;
	case -ECANCELED: return REEL_SKIPPED;
	default: return REEL_FAIL;
	}
}

void reel_ui_report_result(struct ui_snapshot *v, int ret, const char *success)
{
	v->result = result_for(ret);
	switch (v->result) {
	case REEL_PASS: snprintf(v->feedback, sizeof(v->feedback), "%s", success); break;
	case REEL_NO_DEVICE: strcpy(v->feedback, "设备未就绪"); break;
	case REEL_UNSUPPORTED: strcpy(v->feedback, "当前配置暂不支持"); break;
	case REEL_SKIPPED: strcpy(v->feedback, "测试已停止"); break;
	default: snprintf(v->feedback, sizeof(v->feedback), "操作失败 (%d)", ret); break;
	}
}

struct self_context {
	struct ui_snapshot *view;
	unsigned display_steps;
};

static void self_report(enum reel_cap_id id, const struct reel_test_result *result, void *user)
{
	struct self_context *ctx = user;
	struct ui_snapshot *v = ctx->view;
	reel_result_t verdict = result->verdict == REEL_TEST_PASS ? REEL_PASS :
				result->verdict == REEL_TEST_FAIL ? REEL_FAIL : REEL_SKIPPED;
	unsigned row;

	switch (id) {
	case REEL_CAP_DISPLAY:
	case REEL_CAP_BACKLIGHT:
		row = 0;
		if (ctx->display_steps++ != 0U) {
			if (v->checks[row] == REEL_FAIL || verdict == REEL_FAIL) {
				verdict = REEL_FAIL;
			} else if (v->checks[row] == REEL_SKIPPED) {
				verdict = REEL_SKIPPED;
			}
		}
		break;
	case REEL_CAP_TOUCH: row = 1; break;
	case REEL_CAP_PMIC: row = 2; break;
	case REEL_CAP_STORAGE_TF: row = 3; break;
	case REEL_CAP_STORAGE_NOR: row = 4; break;
	default: return;
	}
	v->checks[row] = verdict;
	reel_ui_publish(REEL_SELF, v);
}

static bool self_should_stop(void *user)
{
	ARG_UNUSED(user);
	return reel_ui_stop_requested(REEL_SELF);
}

static bool tone_should_stop(void *user)
{
	ARG_UNUSED(user);
	return reel_ui_stop_requested(REEL_AUDIO);
}

static void selftest(struct ui_snapshot *v)
{
	struct reel_test_summary summary;
	struct self_context context = { .view = v };

	memset(v->checks, 0, sizeof(v->checks));
	v->result = REEL_RUNNING;
	strcpy(v->detail, "正在检查设备");
	v->feedback[0] = '\0';
	reel_ui_publish(REEL_SELF, v);
	int ret = reel_selftest_run_controlled(self_report, self_should_stop, &context, &summary);

	v->result = ret < 0 ? result_for(ret) : ret == 0 ? REEL_PASS : REEL_FAIL;
	strcpy(v->detail, ret == -ECANCELED ? "测试已停止" : "检查完成");
	snprintf(v->feedback, sizeof(v->feedback), "%u 通过 · %u 失败 · %u 跳过",
		 summary.passed, summary.failed, summary.skipped);
	printk("reel: UI self-test %u passed, %u failed, %u skipped%s\n",
	       summary.passed, summary.failed, summary.skipped, ret == -ECANCELED ? " (stopped)" : "");
}

static int interface_check(int32_t index, struct ui_snapshot *v)
{
	int ret;

	switch (index) {
	case 0: {
		struct reel_uart_info info;

		ret = reel_uart2_get_info(&info);
		if (!ret) {
			snprintf(v->feedback, sizeof(v->feedback), "UART2 · %u baud", info.baudrate);
		}
		break;
	}
	case 1: {
		struct reel_i2c_presence info;

		ret = reel_i2c_probe_board(&info);
		if (!ret) {
			snprintf(v->feedback, sizeof(v->feedback), "BQ24259 %s · MAX17055 %s · GT911 %s",
				 info.charger ? "OK" : "—", info.fuel_gauge ? "OK" : "—", info.touch ? "OK" : "—");
			if (!(info.charger && info.fuel_gauge && info.touch)) {
				v->result = REEL_NO_DEVICE;
			}
		}
		break;
	}
	case 2: {
		struct reel_dma_test_result info;

		ret = reel_dma_copy_test(4096, &info);
		if (!ret) {
			snprintf(v->feedback, sizeof(v->feedback), "DMA · %u B · %u ms",
				 (unsigned)info.bytes, info.elapsed_ms);
		}
		break;
	}
	case 3: {
		struct reel_gpio_info info;

		ret = reel_gpio_get_info(&info);
		if (!ret) {
			snprintf(v->feedback, sizeof(v->feedback), "GPIO 0x%02X · CD %u · IRQ %u/%u",
				 info.banks_ready, info.card_detect, info.pwr_int, info.touch_int);
		}
		break;
	}
	default: ret = -EINVAL; break;
	}
	return ret;
}

static void loop_progress(uint8_t peak, void *user)
{
	struct ui_snapshot *v = user;

	v->level = peak;
	reel_ui_publish(REEL_AUDIO, v);
}

void reel_ui_run_command(const struct ui_command *command, struct ui_snapshot *v,
			 uint8_t audio_level)
{
	reel_page_t page = command->page;
	int ret = -ENOTSUP;
	const char *message = "检查通过";

	if (command->action == REEL_START && page == REEL_SELF) {
		selftest(v);
		return;
	}
	v->result = REEL_RUNNING;
	strcpy(v->feedback, "正在检查设备");
	if (page == REEL_AUDIO) {
		strcpy(v->headline, command->action == REEL_AUDIO_LOOP ? "正在回环" : "正在试音");
		if (command->action == REEL_AUDIO_LOOP) {
			strcpy(v->detail, "对着麦克风说话");
		}
	}
	reel_ui_publish(page, v);
	if (command->action == REEL_REFRESH) {
		if (page == REEL_CHARGER) {
			struct reel_charger_info info;

			ret = reel_charger_get_info(&info);
		} else if (page == REEL_GAUGE) {
			struct reel_fg_info info;

			ret = reel_fg_get_info(&info);
		} else if (page == REEL_RAILS) {
			ret = reel_ui_sample_power_rails(v);
		}
		message = "读数已刷新";
	} else if (command->action == REEL_AUDIO_LOOP && page == REEL_AUDIO) {
		ret = tone_should_stop(NULL) ? -ECANCELED :
		      reel_audio_loopback(CONFIG_REEL_AUDIO_LOOP_UI_DURATION_MS, audio_level,
					  tone_should_stop, loop_progress, v);
		v->level = 0;
		message = "麦克风回环已完成";
	} else if (command->action == REEL_CHARGER_FAULT && page == REEL_CHARGER) {
		uint8_t latched, current;

		ret = reel_charger_read_faults(&latched, &current);
		if (ret == 0) {
			uint8_t fault = current ? current : latched;
			static const char *const charge_faults[] = { "正常", "输入", "过热", "超时" };

			snprintf(v->feedback, sizeof(v->feedback), "充电 %s · NTC %u · WDG %u\nOTG %u · BAT %u",
				 charge_faults[(fault >> 4) & 3], fault & 3, !!(fault & 0x80),
				 !!(fault & 0x40), !!(fault & 8));
			v->result = fault ? REEL_FAIL : REEL_PASS;
			return;
		}
	} else if (command->action == REEL_CHARGER_OTG && page == REEL_CHARGER) {
		ret = reel_charger_test_otg();
		message = "OTG 已验证并关闭";
		if (ret == -ENOTRECOVERABLE) {
			strcpy(v->feedback, "OTG 状态恢复失败");
			v->result = REEL_FAIL;
			return;
		}
		if (ret == -EBUSY || ret == -EAGAIN || ret == -EALREADY || ret == -EIO) {
			strcpy(v->feedback, ret == -EBUSY ? "充电器仍检测到外部电源" :
			       ret == -EAGAIN ? "电池低于 3.4 V" :
			       ret == -EALREADY ? "OTG 已处于升压状态" : "OTG 未建立升压");
			v->result = REEL_NO_DEVICE;
			return;
		}
	} else if (command->action == REEL_USB_SELECT_MEDIA && page == REEL_USB_DEVICE) {
		enum reel_usb_storage_medium medium = (enum reel_usb_storage_medium)command->value;
		struct reel_usb_info info;

		ret = reel_usb_storage_select(medium);
		message = "本地 FAT 已挂载";
		if (ret == -EBUSY) {
			strcpy(v->feedback, "请先安全弹出，再停止共享");
			v->result = REEL_NO_DEVICE;
			return;
		}
		if (ret != 0 && reel_usb_get_info(&info) == 0 &&
		    info.mode == REEL_USB_MODE_DEVICE && info.storage_selected == medium) {
			strcpy(v->feedback, !info.storage_ready ? "所选介质未就绪" : "所选介质的 FAT 未挂载");
			v->result = REEL_NO_DEVICE;
			return;
		}
	} else if (command->action == REEL_USB_SHARE && page == REEL_USB_DEVICE) {
		struct reel_usb_info info;

		ret = reel_usb_get_info(&info);
		if (ret == 0 && info.mode == REEL_USB_MODE_DEVICE && info.stack_ready) {
			ret = reel_usb_device_set_enabled(!info.storage_sharing);
			message = info.storage_sharing ? "共享已停止" : "共享已开启";
		} else {
			ret = -ENOTSUP;
		}
	} else if (command->action == REEL_USB_OTG && page == REEL_USB_HOST) {
		struct reel_usb_info info;

		ret = reel_usb_get_info(&info);
		if (ret == 0 && !info.otg_power_valid) {
			ret = -ENOTSUP;
		} else if (ret == 0) {
			if (info.external_vbus && !info.otg_power) {
				strcpy(v->feedback, "外部 VBUS 正在供电");
				v->result = REEL_NO_DEVICE;
				return;
			}
			ret = reel_usb_set_otg_power(!info.otg_power);
			message = info.otg_power ? "OTG 供电已关闭" : "OTG 供电已开启";
		}
		if (ret == -EBUSY) {
			strcpy(v->feedback, "充电器仍检测到外部电源");
			v->result = REEL_NO_DEVICE;
			return;
		}
	} else if (command->action == REEL_GAUGE_ALERT && page == REEL_GAUGE) {
		uint16_t status;

		ret = reel_fg_read_reg(0x00, &status);
		if (!ret) {
			snprintf(v->feedback, sizeof(v->feedback), "状态寄存器 0x%04X", status);
			v->result = REEL_PASS;
			return;
		}
	} else if (command->action == REEL_START) {
		switch (page) {
		case REEL_TF: {
			uint8_t sector[512];

			ret = reel_tf_read(0, sector, 1);
			message = "扇区 0 读取完成";
			break;
		}
		case REEL_NOR: {
			uint8_t bytes[64];

			ret = reel_nor_read(0, bytes, sizeof(bytes));
			message = "起始 64 B 读取完成";
			break;
		}
		case REEL_AUDIO:
			ret = tone_should_stop(NULL) ? -ECANCELED :
			      reel_audio_tone_controlled(440, 900, audio_level,
							 tone_should_stop, NULL);
			if (tone_should_stop(NULL)) {
				ret = -ECANCELED;
			}
			message = "试音已完成";
			break;
		case REEL_USB_DEVICE:
		case REEL_USB_HOST: {
			struct reel_usb_info info;

			ret = reel_usb_get_info(&info);
			if (!ret) {
				ret = info.mode == (page == REEL_USB_HOST ? REEL_USB_MODE_HOST : REEL_USB_MODE_DEVICE) ?
				      reel_usb_test() : -ENOTSUP;
			}
			message = page == REEL_USB_HOST ? "U 盘首块读取通过" : "已确认介质容量";
			if (page == REEL_USB_DEVICE && ret == -ENODATA) {
				ret = -ENOMEDIUM;
			}
			break;
		}
		case REEL_SYSTEM:
			ret = 0;
			for (int32_t i = 0; i < 4; ++i) {
				ret = interface_check(i, v);
				if (ret || v->result == REEL_NO_DEVICE) {
					if (!ret) {
						return;
					}
					break;
				}
			}
			message = "接口检查完成";
			break;
		default: break;
		}
	} else if (command->action == REEL_INTERFACE_TEST && page == REEL_SYSTEM) {
		ret = interface_check(command->value, v);
		if (!ret) {
			if (v->result == REEL_RUNNING) {
				v->result = REEL_PASS;
			}
			return;
		}
	}
	reel_ui_report_result(v, ret, message);
}
