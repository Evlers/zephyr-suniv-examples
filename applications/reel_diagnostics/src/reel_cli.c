/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * `reel` command line front end.  Every command below only formats backend
 * results; no device register or driver API is touched from this file.
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/drivers/charger/bq24259.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "reel_backend.h"

/* shell_strtoul() returns the parsed value and reports errors separately. */
static bool parse_ul(const char *str, int base, unsigned long *out)
{
	int err = 0;
	unsigned long value = shell_strtoul(str, base, &err);

	if (err != 0) {
		return false;
	}

	*out = value;
	return true;
}

static bool parse_u32_base(const char *str, int base, uint32_t *out)
{
	unsigned long value;

	if (!parse_ul(str, base, &value) || value > UINT32_MAX) {
		return false;
	}

	*out = (uint32_t)value;
	return true;
}

static bool parse_u32(const char *str, uint32_t *out)
{
	return parse_u32_base(str, 10, out);
}

static const char *avail_str(enum reel_avail avail)
{
	switch (avail) {
	case REEL_AVAIL_READY:
		return "ready";
	case REEL_AVAIL_DISABLED:
		return "disabled";
	case REEL_AVAIL_NO_DEVICE:
		return "no-device";
	case REEL_AVAIL_UNSUPPORTED:
		return "unsupported";
	default:
		return "unknown";
	}
}

static const char *verdict_str(enum reel_test_verdict verdict)
{
	switch (verdict) {
	case REEL_TEST_PASS:
		return "PASS";
	case REEL_TEST_SKIP:
		return "SKIP";
	case REEL_TEST_FAIL:
		return "FAIL";
	default:
		return "????";
	}
}

static const char *charger_online_str(enum reel_charger_online online)
{
	switch (online) {
	case REEL_CHARGER_OFFLINE:
		return "offline";
	case REEL_CHARGER_FIXED:
		return "fixed";
	case REEL_CHARGER_PROGRAMMABLE:
		return "programmable";
	default:
		return "unknown";
	}
}

static const char *charger_state_str(enum reel_charger_state state)
{
	switch (state) {
	case REEL_CHARGER_DISCHARGING:
		return "discharging";
	case REEL_CHARGER_CHARGING:
		return "charging";
	case REEL_CHARGER_NOT_CHARGING:
		return "not-charging";
	case REEL_CHARGER_FULL:
		return "full";
	default:
		return "unknown";
	}
}

static const char *usb_mode_str(enum reel_usb_mode mode)
{
	switch (mode) {
	case REEL_USB_MODE_DEVICE:
		return "device";
	case REEL_USB_MODE_HOST:
		return "host";
	default:
		return "none";
	}
}

static void print_cap(const struct shell *sh, enum reel_cap_id id)
{
	struct reel_cap_info cap = reel_cap_info(id);

	shell_print(sh, "%-12s %-12s %-18s %s", cap.name, avail_str(cap.avail),
		    cap.device != NULL ? cap.device : "-",
		    cap.reason != NULL ? cap.reason : "");
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "%-12s %-12s %-18s %s", "capability", "availability",
		    "device", "reason");
	for (enum reel_cap_id id = 0; id < REEL_CAP_COUNT; id++) {
		print_cap(sh, id);
	}

	return 0;
}

static void selftest_report(enum reel_cap_id id,
			    const struct reel_test_result *result, void *user)
{
	const struct shell *sh = user;
	struct reel_cap_info cap = reel_cap_info(id);

	shell_print(sh, "%-4s %-12s %-18s %s", verdict_str(result->verdict),
		    cap.name, cap.device != NULL ? cap.device : "-",
		    result->detail != NULL ? result->detail : "");
	if (result->verdict == REEL_TEST_FAIL && result->err != 0) {
		shell_print(sh, "     failure errno %d", result->err);
	}
}

static int cmd_selftest(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_test_summary summary;
	int failures;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "reel selftest: safe/read-only checks only");
	failures = reel_selftest_run(selftest_report, (void *)sh, &summary);
	shell_print(sh, "selftest: %u passed, %u failed, %u skipped",
		    summary.passed, summary.failed, summary.skipped);

	return failures == 0 ? 0 : -EIO;
}

/* ------------------------------------------------------------------------- */
/* Display / backlight                                                       */
/* ------------------------------------------------------------------------- */

static int cmd_display_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_display_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_display_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "display info: %d", ret);
		return ret;
	}

	shell_print(sh, "%ux%u, %u bytes/pixel, brightness %u, blanked %d",
		    info.width, info.height, info.bytes_per_pixel,
		    info.brightness, info.blanked);

	return 0;
}

static int cmd_display_stats(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_display_stats stats;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_display_get_stats(&stats);
	if (ret != 0) {
		shell_error(sh, "display stats: %d", ret);
		return ret;
	}

	shell_print(sh, "frames=%u swaps=%u vsync=%u vsync_timeouts=%u",
		    stats.frames, stats.swaps, stats.vsync, stats.vsync_timeouts);
	shell_print(sh, "debe_load_timeouts=%u frame_drops=%u dma_copies=%u "
		    "dma_fallbacks=%u blanked=%d",
		    stats.debe_load_timeouts, stats.frame_drops, stats.dma_copies,
		    stats.dma_fallbacks, stats.blanked);

	return 0;
}

static int cmd_display_fill(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t r, g, b;
	int ret;

	if (argc != 4U || !parse_u32(argv[1], &r) || !parse_u32(argv[2], &g) ||
	    !parse_u32(argv[3], &b) || r > 255U || g > 255U || b > 255U) {
		shell_error(sh, "usage: reel display fill <r> <g> <b> (0..255)");
		return -EINVAL;
	}

	ret = reel_display_fill((uint8_t)r, (uint8_t)g, (uint8_t)b);
	if (ret != 0) {
		shell_error(sh, "display fill: %d", ret);
		return ret;
	}

	shell_print(sh, "frame filled with RGB(%u,%u,%u); visual result not "
		    "verifiable from software", r, g, b);
	return 0;
}

static int cmd_display_bars(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_display_fill_bars();
	if (ret != 0) {
		shell_error(sh, "display bars: %d", ret);
		return ret;
	}

	shell_print(sh, "colour bars written; visual result not verifiable from "
		    "software");
	return 0;
}

static int cmd_display_read(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_display_info info;
	uint8_t pixels[2U * 2U * 4U];
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_display_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "display info: %d", ret);
		return ret;
	}

	ret = reel_display_read(0U, 0U, 2U, 2U, pixels, sizeof(pixels));
	if (ret != 0) {
		shell_error(sh, "display read: %d", ret);
		return ret;
	}

	shell_print(sh, "2x2 pixels (%u bytes/pixel):", info.bytes_per_pixel);
	for (size_t i = 0U; i < 4U * info.bytes_per_pixel; i++) {
		printk("%02x%s", pixels[i],
		       (i + 1U) % (2U * info.bytes_per_pixel) == 0U ? "\n" : " ");
	}

	return 0;
}

static int cmd_display_brightness(const struct shell *sh, size_t argc,
				  char **argv)
{
	uint32_t value;
	int ret;

	if (argc != 2U || !parse_u32(argv[1], &value) || value > 255U) {
		shell_error(sh, "usage: reel display brightness <0..255>");
		return -EINVAL;
	}

	ret = reel_display_set_brightness((uint8_t)value);
	if (ret != 0) {
		shell_error(sh, "display brightness: %d", ret);
		return ret;
	}

	shell_print(sh, "brightness %u", value);
	return 0;
}

static int cmd_display_blank(const struct shell *sh, size_t argc, char **argv)
{
	bool on;
	int ret;

	if (argc != 2U || (strcmp(argv[1], "on") != 0 &&
			   strcmp(argv[1], "off") != 0)) {
		shell_error(sh, "usage: reel display blank <on|off>");
		return -EINVAL;
	}

	on = strcmp(argv[1], "on") == 0;
	ret = reel_display_blank(on);
	if (ret != 0) {
		shell_error(sh, "display blank: %d", ret);
		return ret;
	}

	shell_print(sh, "blanking %s", on ? "on" : "off");
	return 0;
}

static int cmd_backlight_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_display_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	print_cap(sh, REEL_CAP_BACKLIGHT);
	ret = reel_display_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "backlight brightness: %d", ret);
		return ret;
	}
	shell_print(sh, "brightness %u", info.brightness);

	return 0;
}

static int cmd_backlight_brightness(const struct shell *sh, size_t argc,
				    char **argv)
{
	return cmd_display_brightness(sh, argc, argv);
}

/* ------------------------------------------------------------------------- */
/* Touch                                                                     */
/* ------------------------------------------------------------------------- */

static int cmd_touch_status(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_touch_status status;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	print_cap(sh, REEL_CAP_TOUCH);
	reel_touch_get_status(&status);

	shell_print(sh, "events=%u presses=%u pressed=%d last=%u,%u at %lld ms",
		    status.events, status.presses, status.pressed, status.last_x,
		    status.last_y, status.last_event_ms);

	return 0;
}

static int cmd_touch_watch(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t seconds = 3U;
	uint32_t count = 0U;
	int64_t end;
	int ret;

	if (argc > 1U && !parse_u32(argv[1], &seconds)) {
		shell_error(sh, "usage: reel touch watch [seconds]");
		return -EINVAL;
	}
	if (seconds == 0U || seconds > 60U) {
		shell_error(sh, "watch window is 1..60 seconds");
		return -EINVAL;
	}

	end = k_uptime_get() + (int64_t)seconds * 1000;
	while (k_uptime_get() < end) {
		struct reel_touch_event event;

		ret = reel_touch_read(&event, 100U);
		if (ret == 0) {
			count++;
			shell_print(sh, "type=%u code=%u value=%d t=%lld ms",
				    event.type, event.code, event.value,
				    event.timestamp_ms);
		} else if (ret != -EAGAIN) {
			shell_error(sh, "touch read: %d", ret);
			return ret;
		}
	}

	shell_print(sh, "%u events in %u s%s", count, seconds,
		    count == 0U ? " (no physical touch; unverified)" : "");
	return 0;
}

/* ------------------------------------------------------------------------- */
/* Audio                                                                     */
/* ------------------------------------------------------------------------- */

static int cmd_audio_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_audio_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_audio_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "audio info: %d", ret);
		return ret;
	}

	shell_print(sh, "codec_ready=%d running=%d tx_blocks=%u rx_blocks=%u "
		    "tx_errors=%u rx_errors=%u",
		    info.codec_ready, info.running, info.tx_blocks,
		    info.rx_blocks, info.tx_errors, info.rx_errors);

	shell_print(sh, "loop_rx_peak=%u loop_tx_peak=%u (signed 16-bit PCM counts)",
		    info.loop_rx_peak, info.loop_tx_peak);
	return 0;
}

static int cmd_audio_loopback(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t duration = 3000U;

	if (argc > 1U && !parse_u32(argv[1], &duration)) {
		return -EINVAL;
	}
	int ret = reel_audio_loopback(duration, CONFIG_REEL_AUDIO_DEFAULT_VOLUME,
				      NULL, NULL, NULL);

	if (ret) {
		shell_error(sh, "mic loopback failed: %d", ret);
	} else {
		shell_print(sh, "mic loopback completed and stopped");
	}
	return ret;
}

static int cmd_audio_tone(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t freq = 440U;
	uint32_t ms = 300U;
	int ret;

	if (argc > 1U && !parse_u32(argv[1], &freq)) {
		shell_error(sh, "usage: reel audio tone [freq-hz] [ms]");
		return -EINVAL;
	}
	if (argc > 2U && !parse_u32(argv[2], &ms)) {
		shell_error(sh, "usage: reel audio tone [freq-hz] [ms]");
		return -EINVAL;
	}

	ret = reel_audio_tone((uint16_t)freq, ms);
	if (ret != 0) {
		shell_error(sh, "audio tone: %d", ret);
		return ret;
	}

	shell_print(sh, "tone %u Hz for %u ms completed and stopped; sound output "
		    "is not verifiable from software", freq, ms);
	return 0;
}

/* ------------------------------------------------------------------------- */
/* Storage                                                                   */
/* ------------------------------------------------------------------------- */

static int cmd_nor_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_storage_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_nor_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "nor info: %d", ret);
		return ret;
	}

	shell_print(sh, "%llu bytes, %u sectors of %u bytes",
		    (unsigned long long)info.size_bytes, info.sector_count,
		    info.sector_size);
	return 0;
}

static int cmd_nor_read(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t buf[64];
	uint32_t offset;
	uint32_t len = 16U;
	uint32_t i;
	int ret;

	if (argc < 2U || argc > 3U || !parse_u32_base(argv[1], 0, &offset) ||
	    (argc == 3U && !parse_u32_base(argv[2], 0, &len)) ||
	    len == 0U || len > sizeof(buf)) {
		shell_error(sh, "usage: reel storage nor read <offset> [len<=64]");
		return -EINVAL;
	}

	ret = reel_nor_read(offset, buf, len);
	if (ret != 0) {
		shell_error(sh, "nor read: %d", ret);
		return ret;
	}

	for (i = 0U; i < len; i++) {
		printk("%02x%s", buf[i], (i % 16U) == 15U || i + 1U == len ?
		       "\n" : " ");
	}
	return 0;
}

static int cmd_nor_test(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_storage_info info;
	uint8_t sample[16];
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_nor_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "nor geometry: %d", ret);
		return ret;
	}
	ret = reel_nor_read(0U, sample, sizeof(sample));
	if (ret != 0) {
		shell_error(sh, "nor read: %d", ret);
		return ret;
	}

	shell_print(sh, "nor test OK: %u-byte sectors, first bytes %02x %02x "
		    "%02x %02x", info.sector_size, sample[0], sample[1],
		    sample[2], sample[3]);
	return 0;
}

static int cmd_tf_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_storage_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_tf_get_info(&info);
	if (ret == -ENODEV) {
		shell_print(sh, "no TF card present");
		return 0;
	}
	if (ret != 0) {
		shell_error(sh, "tf info: %d", ret);
		return ret;
	}

	shell_print(sh, "%llu bytes, %u sectors of %u bytes",
		    (unsigned long long)info.size_bytes, info.sector_count,
		    info.sector_size);
	return 0;
}

static int cmd_tf_read(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t sector[512];
	uint32_t index;
	int ret;

	if (argc != 2U || !parse_u32(argv[1], &index)) {
		shell_error(sh, "usage: reel storage tf read <sector>");
		return -EINVAL;
	}

	ret = reel_tf_read(index, sector, 1U);
	if (ret != 0) {
		shell_error(sh, "tf read: %d", ret);
		return ret;
	}

	shell_print(sh, "sector %u: %02x %02x %02x %02x %02x %02x %02x %02x",
		    index, sector[0], sector[1], sector[2], sector[3], sector[4],
		    sector[5], sector[6], sector[7]);
	return 0;
}

static int cmd_tf_test(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_storage_info info;
	uint8_t sector[512];
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_tf_get_info(&info);
	if (ret == -ENODEV) {
		shell_print(sh, "no TF card present; test skipped");
		return 0;
	}
	if (ret != 0) {
		shell_error(sh, "tf info: %d", ret);
		return ret;
	}
	ret = reel_tf_read(0U, sector, 1U);
	if (ret != 0) {
		shell_error(sh, "tf read: %d", ret);
		return ret;
	}

	shell_print(sh, "tf test OK: %u sectors, sector 0 readable", info.sector_count);
	return 0;
}

/* ------------------------------------------------------------------------- */
/* USB / video / ESP32                                                       */
/* ------------------------------------------------------------------------- */

static int cmd_usb_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_usb_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_usb_get_info(&info);
	if (ret != 0) {
		shell_print(sh, "USB not built into this image");
		return 0;
	}

	shell_print(sh, "mode=%s controller=%s ready=%d stack=%d enumerated=%d",
		    usb_mode_str(info.mode), info.controller != NULL ? info.controller : "-",
		    info.controller_ready, info.stack_ready, info.enumerated);
	if (info.mode == REEL_USB_MODE_DEVICE) {
		shell_print(sh,
			    "storage media=%s selected=%s sharing=%d ready=%d mounted=%d host=%d capacity=%llu MiB",
			    info.storage_media != NULL ? info.storage_media : "-",
			    info.storage_selected == REEL_USB_STORAGE_TF ? "TF" : "NOR",
			    info.storage_sharing, info.storage_ready, info.storage_mounted,
			    info.storage_host,
			    (unsigned long long)(info.capacity_bytes / (1024ULL * 1024ULL)));
		if (info.storage_reason != NULL) {
			shell_print(sh, "storage reason: %s", info.storage_reason);
		}
	}
	shell_print(sh, "OTG power=%d valid=%d external_vbus=%d",
		    info.otg_power, info.otg_power_valid, info.external_vbus);
	return 0;
}

#if IS_ENABLED(CONFIG_USBD_MSC_CLASS)
static int cmd_usb_mount(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_usb_storage_mount();
	shell_print(sh, "local FAT mount: %d", ret);
	return ret;
}

static int cmd_usb_unmount(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_usb_storage_unmount();
	shell_print(sh, "local FAT unmount: %d", ret);
	return ret;
}

static int cmd_usb_select(const struct shell *sh, size_t argc, char **argv)
{
	enum reel_usb_storage_medium medium;
	int ret;

	if (argc != 2 ||
	    (strcmp(argv[1], "nor") != 0 && strcmp(argv[1], "tf") != 0)) {
		shell_print(sh, "usage: reel usb select <nor|tf>");
		return -EINVAL;
	}

	medium = strcmp(argv[1], "tf") == 0 ? REEL_USB_STORAGE_TF :
					      REEL_USB_STORAGE_NOR;
	ret = reel_usb_storage_select(medium);
	shell_print(sh, "select %s: %d", argv[1], ret);
	return ret;
}

static int cmd_usb_disconnect(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_usb_device_set_enabled(false);
	shell_print(sh, "USB device disconnect: %d", ret);
	return ret;
}

static int cmd_usb_connect(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_usb_device_set_enabled(true);
	shell_print(sh, "USB device connect: %d", ret);
	return ret;
}

static int cmd_usb_format(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	if (argc != 2 || strcmp(argv[1], "confirm") != 0) {
		shell_print(sh, "usage: reel usb format confirm");
		shell_print(sh, "erases the selected medium and creates a FAT volume");
		return -EINVAL;
	}

	ret = reel_usb_storage_format();
	shell_print(sh, "format: %d", ret);
	return ret;
}
#endif

static int cmd_usb_power(const struct shell *sh, size_t argc, char **argv)
{
	const char *state = argc > 1 ? argv[1] : "";
	bool enable;
	int ret;

	if (argc != 2 || (strcmp(state, "on") != 0 && strcmp(state, "off") != 0)) {
		shell_print(sh, "usage: reel usb power <on|off>");
		return -EINVAL;
	}

	enable = strcmp(state, "on") == 0;
	ret = reel_usb_set_otg_power(enable);
	shell_print(sh, "USB OTG power %s (%d)", enable ? "on" : "off", ret);
	return ret;
}

static int cmd_video_csi(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	print_cap(sh, REEL_CAP_VIDEO_CSI);
	return 0;
}

static int cmd_video_cvbs(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	print_cap(sh, REEL_CAP_VIDEO_CVBS);
	return 0;
}

static int cmd_esp32(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	print_cap(sh, REEL_CAP_ESP32_C3);
	return 0;
}

/* ------------------------------------------------------------------------- */
/* Bus: UART2, TWI0, DMA, GPIO                                               */
/* ------------------------------------------------------------------------- */

static int cmd_bus_uart2(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_uart_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_uart2_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "uart2 info: %d", ret);
		return ret;
	}

	shell_print(sh, "%u baud, %u data bits, %u stop bits, parity %u",
		    info.baudrate, info.data_bits, info.stop_bits, info.parity);
	return 0;
}

static int cmd_bus_i2c(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t addrs[32];
	size_t count = 0U;
	int ret;

	if (argc != 2U || strcmp(argv[1], "scan") != 0) {
		shell_error(sh, "usage: reel bus i2c scan");
		return -EINVAL;
	}

	ret = reel_i2c_scan(addrs, ARRAY_SIZE(addrs), &count);
	if (ret != 0) {
		shell_error(sh, "i2c scan: %d", ret);
		return ret;
	}

	shell_print(sh, "%u device(s)", (unsigned int)count);
	for (size_t i = 0U; i < count; i++) {
		printk("  0x%02x\n", addrs[i]);
	}
	return 0;
}

static int cmd_bus_dma(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_dma_test_result result;
	uint32_t bytes = 4096U;
	int ret;

	if (argc > 1U && !parse_u32(argv[1], &bytes)) {
		shell_error(sh, "usage: reel bus dma [bytes<=4096]");
		return -EINVAL;
	}

	ret = reel_dma_copy_test(bytes, &result);
	if (ret != 0) {
		shell_error(sh, "dma copy: %d", ret);
		return ret;
	}

	shell_print(sh, "DMA copy OK: %u bytes in %u ms", result.bytes,
		    result.elapsed_ms);
	return 0;
}

static int cmd_bus_gpio(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_gpio_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_gpio_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "gpio info: %d", ret);
		return ret;
	}

	shell_print(sh, "banks ready mask=0x%02x (bit0=PA .. bit5=PF)",
		    info.banks_ready);
	shell_print(sh, "raw PE4 card-detect=%d PE3 pwr-int=%d PE10 touch-int=%d",
		    info.card_detect, info.pwr_int, info.touch_int);
	return 0;
}

/* ------------------------------------------------------------------------- */
/* PMIC                                                                      */
/* ------------------------------------------------------------------------- */

static const char *input_source_str(uint8_t source)
{
	switch (source) {
	case BQ24259_INPUT_USB_HOST:
		return "USB host";
	case BQ24259_INPUT_ADAPTER:
		return "adapter";
	case BQ24259_INPUT_OTG:
		return "OTG output";
	default:
		return "unknown";
	}
}

static int cmd_pmic_status(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_charger_info charger;
	struct reel_fg_info fg;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_charger_get_info(&charger);
	if (ret == 0) {
		shell_print(sh, "BQ24259: online=%s state=%s charge_type=%u "
			    "health=%u", charger_online_str(charger.online),
			    charger_state_str(charger.state), charger.charge_type,
			    charger.health);
		shell_print(sh, "  %u uA fast, %u uA precharge, %u uA term, "
			    "%u uV charge", charger.const_charge_current_ua,
			    charger.precharge_current_ua,
			    charger.charge_term_current_ua,
			    charger.const_charge_voltage_uv);
		shell_print(sh, "  OTG=%s watchdog=%u ms",
			    charger.otg_valid ? (charger.otg_enabled ? "on" : "off") :
						"unavailable",
			    charger.watchdog_ms);
		if (charger.batfet_valid) {
			shell_print(sh, "  BATFET=%s", charger.batfet_enabled ? "on" : "off");
		}
		shell_print(sh, "  input limit %u mV / %u mA, SYS_MIN %u mV, BOOST %u mV",
			    charger.input_voltage_limit_uv / 1000U, charger.input_current_limit_ua / 1000U,
			    charger.sys_uv / 1000U, charger.boost_uv / 1000U);
		if (charger.boost_limit_ua != 0U) {
			shell_print(sh, "  OTG current limit %u mA", charger.boost_limit_ua / 1000U);
		}
		if (charger.system_status_valid) {
			shell_print(sh, "  source=%s PG=%d DPM=%d thermal=%d SYS_MIN active=%d",
				    input_source_str(charger.input_source), charger.power_good,
				    charger.in_dpm, charger.thermal_regulation,
				    charger.system_min_regulation);
		}
		if (charger.fault_valid) {
			shell_print(sh, "  REG09 latched=0x%02x current=0x%02x", charger.latched_fault,
				    charger.current_fault);
		}
	} else {
		shell_print(sh, "BQ24259 unavailable (%d)", ret);
	}

	ret = reel_fg_get_info(&fg);
	if (ret == 0) {
		shell_print(sh, "fuel gauge: %d mV, %d mA (avg %d mA), %d mC, "
			    "SOC %u%%", fg.voltage_uv / 1000,
			    fg.current_ua / 1000, fg.avg_current_ua / 1000,
			    fg.temperature_mc, fg.relative_soc_pct);
		shell_print(sh, "  %u/%u mAh, design %u mAh, cycles %u, "
			    "present=%d POR=%d",
			    fg.remaining_capacity_uah / 1000,
			    fg.full_capacity_uah / 1000,
			    fg.design_capacity_uah / 1000, fg.cycle_count,
			    fg.present, fg.por);
		shell_print(sh, "  temperature source=%s ready=%d TTE=%d min",
			    fg.external_thermistor ? "external NTC" : "die", fg.data_ready,
			    fg.runtime_to_empty_valid ? (int)fg.runtime_to_empty_min : -1);
		if (fg.die_temperature_valid) {
			shell_print(sh, "  die temperature %d mC", fg.die_temperature_mc);
		}
	} else {
		shell_print(sh, "fuel gauge unavailable (%d)", ret);
	}

	return 0;
}

static int cmd_pmic_charge(const struct shell *sh, size_t argc, char **argv)
{
	bool enable;
	int ret;

	ARG_UNUSED(argc);

	if (strcmp(argv[1], "on") == 0) {
		enable = true;
	} else if (strcmp(argv[1], "off") == 0) {
		enable = false;
	} else {
		return -EINVAL;
	}

	ret = reel_charger_set_enabled(enable);
	if (ret == 0) {
		shell_print(sh, "Charging request: %s", enable ? "on" : "off");
	} else {
		shell_error(sh, "Charging request failed (%d)", ret);
	}

	return ret;
}

static const struct {
	const char *name;
	const char *values;
	uint16_t property;
	bool boolean;
} pmic_policy[] = {
	{ "termination", "0/1", BQ24259_PROP_TERMINATION_ENABLED, true },
	{ "safety_hours", "0/5/8/12/20", BQ24259_PROP_SAFETY_TIMER_HOURS, false },
	{ "timer_slowdown", "0/1", BQ24259_PROP_SAFETY_TIMER_SLOWDOWN, true },
	{ "precharge_uv", "2800000/3000000", BQ24259_PROP_PRECHARGE_THRESHOLD_UV, false },
	{ "recharge_uv", "100000/300000", BQ24259_PROP_RECHARGE_OFFSET_UV, false },
	{ "hiz", "0/1", BQ24259_PROP_HIZ_ENABLED, true },
	{ "redetect", "1 starts detection", BQ24259_PROP_INPUT_REDETECT, true },
	{ "force_20pct", "0/1", BQ24259_PROP_FORCE_20_PERCENT, true },
	{ "thermal_c", "60/80/100/120", BQ24259_PROP_THERMAL_REGULATION_C, false },
	{ "boost_hot_c", "55/60/65/0", BQ24259_PROP_BOOST_HOT_C, false },
	{ "boost_cold_c", "-10/-20", BQ24259_PROP_BOOST_COLD_C, false },
};

static int cmd_pmic_policy(const struct shell *sh, size_t argc, char **argv)
{
	int32_t value;
	int ret;

	for (size_t i = 0; i < ARRAY_SIZE(pmic_policy); i++) {
		if (argc > 1 && strcmp(argv[1], pmic_policy[i].name) != 0) {
			continue;
		}

		if (argc == 3) {
			char *end;
			long parsed;

			errno = 0;
			parsed = strtol(argv[2], &end, 10);
			if (errno != 0 || end == argv[2] || *end != '\0' ||
			    !IN_RANGE(parsed, INT32_MIN, INT32_MAX)) {
				return -EINVAL;
			}

			ret = reel_charger_set_policy(pmic_policy[i].property,
						      pmic_policy[i].boolean, (int32_t)parsed);
			if (ret != 0) {
				shell_error(sh, "%s write failed (%d), settings %s",
					    pmic_policy[i].name, ret, pmic_policy[i].values);
				return ret;
			}
		}

		ret = reel_charger_get_policy(pmic_policy[i].property, pmic_policy[i].boolean,
					      &value);
		if (ret != 0) {
			shell_error(sh, "%s read failed (%d)", pmic_policy[i].name, ret);
			return ret;
		}

		shell_print(sh, "%s=%d [%s]", pmic_policy[i].name, value, pmic_policy[i].values);
		if (argc > 1) {
			return 0;
		}
	}

	return argc == 1 ? 0 : -EINVAL;
}

static int cmd_pmic_boost_limit(const struct shell *sh, size_t argc, char **argv)
{
	int32_t ua = 0;
	uint32_t request_ua;
	int ret;

	if (argc == 2) {
		if (!parse_u32(argv[1], &request_ua) || request_ua > INT32_MAX) {
			return -EINVAL;
		}

		ua = request_ua;
		ret = reel_charger_boost_limit(true, &ua);
		if (ret != 0) {
			shell_error(sh, "OTG current limit write failed (%d)", ret);
			return ret;
		}
	}

	ret = reel_charger_boost_limit(false, &ua);
	if (ret == 0) {
		shell_print(sh, "OTG current limit %d uA", ua);
	}

	return ret;
}

static int cmd_pmic_otg(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	int ret = reel_charger_test_otg();

	if (ret) {
		shell_error(sh, "OTG test: %d", ret);
	} else {
		shell_print(sh, "OTG reached boost and restored charger state");
	}
	return ret;
}

static int cmd_pmic_batfet(const struct shell *sh, size_t argc, char **argv)
{
	bool enabled;
	int ret;

	if (argc > 2) {
		shell_print(sh, "usage: reel pmic batfet [on|off]");
		return -EINVAL;
	}

	if (argc == 1) {
		ret = reel_batfet_get(&enabled);
		if (ret) {
			shell_error(sh, "BATFET state: %d", ret);
			return ret;
		}
		shell_print(sh, "BATFET: %s", enabled ? "on" : "off");
		return 0;
	}

	if (strcmp(argv[1], "on") == 0) {
		enabled = true;
	} else if (strcmp(argv[1], "off") == 0) {
		enabled = false;
	} else {
		shell_print(sh, "usage: reel pmic batfet [on|off]");
		return -EINVAL;
	}

	ret = reel_batfet_set(enabled);
	if (ret) {
		shell_error(sh, "BATFET %s: %d", enabled ? "on" : "off", ret);
	} else {
		shell_print(sh, "BATFET %s requested", enabled ? "on" : "off");
	}
	return ret;
}

static int cmd_pmic_rails(const struct shell *sh, size_t argc, char **argv)
{
	static const char *const names[] = { "DC1", "DC2", "DC3", "LDO" };
	struct reel_power_rail rails[REEL_POWER_RAIL_COUNT];
	int ret = reel_ea3056_get_rails(rails);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (ret) {
		shell_error(sh, "EA3056: %d", ret);
		return ret;
	}
	for (unsigned i = 0; i < REEL_POWER_RAIL_COUNT; ++i) {
		shell_print(sh, "EA3056 %s: %u mV set, %s", names[i], rails[i].nominal_mv,
			    rails[i].enable_requested ? "allowed" : "disabled");
	}
	return 0;
}

static int cmd_pmic_rail_set(const struct shell *sh, size_t argc, char **argv)
{
	static const char *const names[] = { "DC1", "DC2", "DC3", "LDO" };
	struct reel_power_rail rails[REEL_POWER_RAIL_COUNT];
	int32_t actual_uv = 0;
	uint32_t mv;
	uint32_t uv;
	unsigned int idx;
	int ret;

	if (argc != 3) {
		shell_print(sh, "usage: reel pmic rail <DC1|DC2|DC3|LDO> <mV>");
		return -EINVAL;
	}
	for (idx = 0; idx < ARRAY_SIZE(names); ++idx) {
		if (strcmp(argv[1], names[idx]) == 0) {
			break;
		}
	}
	if (idx == ARRAY_SIZE(names)) {
		shell_error(sh, "rail must be DC1, DC2, DC3 or LDO");
		return -EINVAL;
	}
	if (!parse_u32(argv[2], &mv) || mv == 0U || mv > (uint32_t)INT32_MAX / 1000U) {
		shell_error(sh, "voltage must be 1..%u mV", (uint32_t)INT32_MAX / 1000U);
		return -EINVAL;
	}

	uv = mv * 1000U;
	ret = reel_ea3056_set_rail(idx, uv, &actual_uv);
	if (ret != 0) {
		shell_error(sh, "EA3056 %s: set %u mV failed (%d)", names[idx], mv, ret);
		return ret;
	}
	ret = reel_ea3056_get_rails(rails);
	if (ret == 0) {
		shell_print(sh, "EA3056 %s: requested %u mV, actual %d mV, %s", names[idx],
			    mv, actual_uv / 1000,
			    rails[idx].enable_requested ? "allowed" : "disabled");
	}
	return ret;
}

static int cmd_pmic_regs(const struct shell *sh, size_t argc, char **argv)
{
	static const uint8_t regs[] = {0x00, 0x01, 0x02, 0x03, 0x04,
				       0x05, 0x06, 0x07, 0x08, 0x0a};
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (size_t i = 0U; i < ARRAY_SIZE(regs); i++) {
		uint8_t value;

		ret = reel_charger_read_reg(regs[i], &value);
		if (ret != 0) {
			shell_error(sh, "REG%02X read failed: %d", regs[i], ret);
			return ret;
		}
		shell_print(sh, "REG%02X = 0x%02x", regs[i], value);
	}

	shell_print(sh, "REG09 not read: reading it clears the fault latch; "
		    "use 'reel pmic fault' explicitly");
	return 0;
}

static int cmd_pmic_fault(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t latched;
	uint8_t current;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "note: reading REG09 clears its latched bits");
	ret = reel_charger_read_faults(&latched, &current);
	if (ret != 0) {
		shell_error(sh, "fault read: %d", ret);
		return ret;
	}

	shell_print(sh, "REG09 latched=0x%02x current=0x%02x", latched, current);
	shell_print(sh, "  watchdog=%u otg=%u bat-ov=%u chrg-fault=%u ntc=%u",
		    (current & 0x80U) ? 1U : 0U, (current & 0x40U) ? 1U : 0U,
		    (current & 0x08U) ? 1U : 0U, (current >> 4) & 0x3U,
		    current & 0x3U);
	return 0;
}

static int cmd_fg_info(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_fg_info info;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_fg_get_info(&info);
	if (ret != 0) {
		shell_error(sh, "fuel gauge info: %d", ret);
		return ret;
	}

	shell_print(sh, "DevName 0x%04x Status 0x%04x FStat 0x%04x",
		    info.device_name, info.status, info.fstat);
	shell_print(sh, "%d mV, %d mA (avg %d mA), %d mC",
		    info.voltage_uv / 1000, info.current_ua / 1000,
		    info.avg_current_ua / 1000, info.temperature_mc);
	shell_print(sh, "SOC %u%%, %u/%u mAh, design %u mAh, cycles %u",
		    info.relative_soc_pct, info.remaining_capacity_uah / 1000,
		    info.full_capacity_uah / 1000,
		    info.design_capacity_uah / 1000, info.cycle_count);
	shell_print(sh, "TTE %s%u min, TTF %s%u min, present=%d POR=%d",
		    info.runtime_to_empty_valid ? "" : "n/a ",
		    info.runtime_to_empty_min,
		    info.runtime_to_full_valid ? "" : "n/a ",
		    info.runtime_to_full_min, info.present, info.por);
	return 0;
}

struct fg_reg_desc {
	uint8_t reg;
	const char *name;
};

static int cmd_fg_regs(const struct shell *sh, size_t argc, char **argv)
{
	static const struct fg_reg_desc regs[] = {
		{ 0x00, "Status" },      { 0x05, "RepCap" },
		{ 0x06, "RepSOC" },      { 0x08, "Temp" },
		{ 0x09, "VCell" },       { 0x0a, "Current" },
		{ 0x0b, "AvgCurrent" },  { 0x10, "FullCapRep" },
		{ 0x11, "TTE" },         { 0x13, "FullSOCThr" },
		{ 0x17, "Cycles" },      { 0x18, "DesignCap" },
		{ 0x1d, "Config" },      { 0x1e, "IChgTerm" },
		{ 0x1f, "AvCap" },       { 0x20, "TTF" },
		{ 0x21, "DevName" },     { 0x23, "FullCapNom" },
		{ 0x34, "DieTemp" },
		{ 0x38, "RComp0" },      { 0x39, "TempCo" },
		{ 0x3a, "VEmpty" },      { 0x3d, "FStat" },
		{ 0xbb, "Config2" },     { 0xdb, "ModelCfg" },
	};
	uint16_t value;
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (size_t i = 0U; i < ARRAY_SIZE(regs); i++) {
		ret = reel_fg_read_reg(regs[i].reg, &value);
		if (ret != 0) {
			shell_print(sh, "0x%02x %-12s error %d", regs[i].reg,
				    regs[i].name, ret);
		} else {
			shell_print(sh, "0x%02x %-12s 0x%04x", regs[i].reg,
				    regs[i].name, value);
		}
	}

	return 0;
}

static void fg_item_report(const char *item, int ret, void *user)
{
	const struct shell *sh = user;

	if (ret == 0) {
		shell_print(sh, "  PASS %s", item);
	} else if (ret == -ENODATA || ret == -ENOTSUP) {
		shell_print(sh, "  SKIP %s (%d)", item, ret);
	} else {
		shell_print(sh, "  FAIL %s (%d)", item, ret);
	}
}

static int cmd_charger_selftest(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_test_summary summary = {0};
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_charger_selftest(fg_item_report, (void *)sh, &summary);
	shell_print(sh, "BQ24259 selftest: %u passed, %u failed, %u skipped",
		    summary.passed, summary.failed, summary.skipped);
	return ret < 0 ? ret : (summary.failed == 0U ? 0 : -EIO);
}

static int cmd_fg_selftest(const struct shell *sh, size_t argc, char **argv)
{
	struct reel_test_summary summary = {0};
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = reel_fg_selftest(fg_item_report, (void *)sh, &summary);
	shell_print(sh, "MAX17055 selftest: %u passed, %u failed, %u skipped",
		    summary.passed, summary.failed, summary.skipped);
	return ret < 0 ? ret : (summary.failed == 0U ? 0 : -EIO);
}

static int cmd_fg_poll(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t count = 5U;
	uint32_t interval = 1000U;
	int errors = 0;

	if (argc > 1U && !parse_u32(argv[1], &count)) {
		shell_error(sh, "usage: reel pmic fg poll [count] [interval-ms]");
		return -EINVAL;
	}
	if (argc > 2U && !parse_u32(argv[2], &interval)) {
		shell_error(sh, "usage: reel pmic fg poll [count] [interval-ms]");
		return -EINVAL;
	}
	if (count == 0U || count > 60U || interval < 100U || interval > 60000U) {
		shell_error(sh, "count 1-60, interval 100-60000 ms");
		return -EINVAL;
	}

	for (uint32_t i = 0U; i < count; i++) {
		struct reel_fg_info info;
		int ret = reel_fg_get_info(&info);

		if (ret != 0) {
			errors++;
			shell_print(sh, "[%u] read failed: %d", i, ret);
		} else {
			shell_print(sh, "[%u] t=%u ms V=%d mV I=%d mA SOC=%u%% "
				    "T=%d mC", i, k_uptime_get_32(),
				    info.voltage_uv / 1000,
				    info.current_ua / 1000,
				    info.relative_soc_pct,
				    info.temperature_mc);
		}
		if (i + 1U < count) {
			k_msleep(interval);
		}
	}

	return errors == 0 ? 0 : -EIO;
}

/* ------------------------------------------------------------------------- */
/* Shell registration                                                        */
/* ------------------------------------------------------------------------- */

SHELL_STATIC_SUBCMD_SET_CREATE(display_cmds,
	SHELL_CMD(info, NULL, "Show panel geometry and state", cmd_display_info),
	SHELL_CMD(stats, NULL, "Show VSYNC/frame counters", cmd_display_stats),
	SHELL_CMD_ARG(fill, NULL, "Fill with RGB: fill <r> <g> <b>",
		      cmd_display_fill, 4, 0),
	SHELL_CMD(bars, NULL, "Draw colour bars", cmd_display_bars),
	SHELL_CMD(read, NULL, "Read the top-left 2x2 pixels", cmd_display_read),
	SHELL_CMD_ARG(brightness, NULL, "Set brightness: brightness <0..255>",
		      cmd_display_brightness, 2, 0),
	SHELL_CMD_ARG(blank, NULL, "Blank the panel: blank <on|off>",
		      cmd_display_blank, 2, 0),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(backlight_cmds,
	SHELL_CMD(info, NULL, "Show backlight availability and brightness",
		  cmd_backlight_info),
	SHELL_CMD_ARG(brightness, NULL, "Set brightness: brightness <0..255>",
		      cmd_backlight_brightness, 2, 0),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(touch_cmds,
	SHELL_CMD(status, NULL, "Show touch counters and last position",
		  cmd_touch_status),
	SHELL_CMD_ARG(watch, NULL, "Watch events for [seconds]",
		      cmd_touch_watch, 1, 1),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(audio_cmds,
	SHELL_CMD_ARG(loopback, NULL, "Microphone to speaker: loopback [500..10000 ms]",
		      cmd_audio_loopback, 1, 1),
	SHELL_CMD(info, NULL, "Show codec state and counters", cmd_audio_info),
	SHELL_CMD_ARG(tone, NULL, "Play a tone: tone [freq-hz] [ms]",
		      cmd_audio_tone, 1, 2),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(nor_cmds,
	SHELL_CMD(info, NULL, "Show SPI NOR geometry", cmd_nor_info),
	SHELL_CMD_ARG(read, NULL, "Read bytes: read <offset> [len<=64]",
		      cmd_nor_read, 2, 1),
	SHELL_CMD(test, NULL, "Read-only geometry and read test", cmd_nor_test),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(tf_cmds,
	SHELL_CMD(info, NULL, "Show TF card geometry", cmd_tf_info),
	SHELL_CMD_ARG(read, NULL, "Read one sector: read <sector>",
		      cmd_tf_read, 2, 0),
	SHELL_CMD(test, NULL, "Read-only sector 0 test", cmd_tf_test),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(storage_cmds,
	SHELL_CMD(nor, &nor_cmds, "SPI NOR (read-only)", NULL),
	SHELL_CMD(tf, &tf_cmds, "TF card (read-only)", NULL),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(usb_cmds,
	SHELL_CMD(info, NULL, "Show USB role and controller state", cmd_usb_info),
	SHELL_CMD_ARG(power, NULL, "Set host OTG power: power <on|off>", cmd_usb_power, 2, 0),
#if IS_ENABLED(CONFIG_USBD_MSC_CLASS)
	SHELL_CMD(mount, NULL, "Mount the local FAT volume", cmd_usb_mount),
	SHELL_CMD(unmount, NULL, "Unmount the local FAT volume", cmd_usb_unmount),
	SHELL_CMD_ARG(format, NULL, "Erase and create FAT: format confirm",
		      cmd_usb_format, 2, 0),
	SHELL_CMD_ARG(select, NULL, "Select MSC medium: select <nor|tf>",
		      cmd_usb_select, 2, 0),
	SHELL_CMD(disconnect, NULL, "Disconnect from the USB host", cmd_usb_disconnect),
	SHELL_CMD(connect, NULL, "Reconnect to the USB host", cmd_usb_connect),
#endif
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(video_cmds,
	SHELL_CMD(csi, NULL, "CSI input availability", cmd_video_csi),
	SHELL_CMD(cvbs, NULL, "CVBS input availability", cmd_video_cvbs),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(bus_cmds,
	SHELL_CMD(uart2, NULL, "Show console UART configuration",
		  cmd_bus_uart2),
	SHELL_CMD_ARG(i2c, NULL, "TWI0 scan: i2c scan", cmd_bus_i2c, 2, 0),
	SHELL_CMD_ARG(dma, NULL, "DMA copy test: dma [bytes<=4096]",
		      cmd_bus_dma, 1, 1),
	SHELL_CMD(gpio, NULL, "Show GPIO banks and raw input levels",
		  cmd_bus_gpio),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(charger_cmds,
	SHELL_CMD(selftest, NULL, "Read-only BQ24259 self-test",
		  cmd_charger_selftest),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(fg_cmds,
	SHELL_CMD(info, NULL, "Read-only fuel gauge summary", cmd_fg_info),
	SHELL_CMD(regs, NULL, "Read-only fuel gauge register dump", cmd_fg_regs),
	SHELL_CMD(selftest, NULL, "Read-only cross-check self-test",
		  cmd_fg_selftest),
	SHELL_CMD_ARG(poll, NULL, "Poll: poll [count] [interval-ms]",
		      cmd_fg_poll, 1, 2),
	SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(pmic_cmds,
	SHELL_CMD(status, NULL, "Charger and fuel gauge status", cmd_pmic_status),
	SHELL_CMD_ARG(charge, NULL, "Enable or stop charging: charge <on|off>",
		      cmd_pmic_charge, 2, 0),
	SHELL_CMD_ARG(policy, NULL, "Read or change BQ24259 policy: policy [name] [value]",
		      cmd_pmic_policy, 1, 2),
	SHELL_CMD_ARG(boost_limit, NULL, "OTG current limit: boost_limit [1000000|1500000]",
		      cmd_pmic_boost_limit, 1, 1),
	SHELL_CMD(rails, NULL, "Read EA3056 output settings", cmd_pmic_rails),
	SHELL_CMD_ARG(rail, NULL, "Set EA3056 rail: rail <DC1|DC2|DC3|LDO> <mV>",
		      cmd_pmic_rail_set, 3, 0),
	SHELL_CMD(otg, NULL, "Test 350 ms of boost from battery power", cmd_pmic_otg),
	SHELL_CMD_ARG(batfet, NULL, "Battery FET: batfet [on|off]",
		      cmd_pmic_batfet, 1, 1),
	SHELL_CMD(regs, NULL, "BQ24259 register dump (REG09 excluded)",
		  cmd_pmic_regs),
	SHELL_CMD(fault, NULL, "Read REG09 fault pair (clears the latch)",
		  cmd_pmic_fault),
	SHELL_CMD(charger, &charger_cmds, "BQ24259 read-only diagnostics", NULL),
	SHELL_CMD(fg, &fg_cmds, "MAX17055 read-only diagnostics", NULL),
	SHELL_SUBCMD_SET_END);

static int cmd_hang(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "Deliberately hanging; the watchdog resets the SoC");
	(void)irq_lock();
	for (;;) {
	}

	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(reel_cmds,
	SHELL_CMD(status, NULL, "Show all capabilities and availability",
		  cmd_status),
	SHELL_CMD(selftest, NULL, "Run safe read-only capability self-tests",
		  cmd_selftest),
	SHELL_CMD(display, &display_cmds, "Display and backlight tests", NULL),
	SHELL_CMD(backlight, &backlight_cmds, "Backlight state", NULL),
	SHELL_CMD(touch, &touch_cmds, "Touch input status and events", NULL),
	SHELL_CMD(audio, &audio_cmds, "Audio codec tests", NULL),
	SHELL_CMD(storage, &storage_cmds, "SPI NOR and TF storage", NULL),
	SHELL_CMD(usb, &usb_cmds, "USB role and controller", NULL),
	SHELL_CMD(video, &video_cmds, "Video input availability", NULL),
	SHELL_CMD(esp32, NULL, "ESP32-C3 availability", cmd_esp32),
	SHELL_CMD(bus, &bus_cmds, "UART2, TWI0, DMA and GPIO", NULL),
	SHELL_CMD(pmic, &pmic_cmds, "BQ24259/MAX17055 diagnostics and charger policy",
		  NULL),
	SHELL_CMD(hang, NULL, "Deliberately hang to test the watchdog",
		  cmd_hang),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(reel, &reel_cmds, "Evlers Reel diagnostics", NULL);
