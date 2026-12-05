/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel RGB display acceptance entry.  Exercises the standard Display API,
 * DEBE scanout, TCON VSYNC swap and the optional DDMA copy path.
 */

#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>

#define PANEL_WIDTH  480U
#define PANEL_HEIGHT 800U
#define PANEL_BYTES  (PANEL_WIDTH * PANEL_HEIGHT * 2U)

static const struct device *const display = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
static uint16_t pattern[PANEL_WIDTH * PANEL_HEIGHT] __aligned(32);
static uint16_t tile[64 * 64] __aligned(32);

#define STRESS_STACK_SIZE 2048U
static K_THREAD_STACK_DEFINE(stress_stack, STRESS_STACK_SIZE);
static struct k_thread stress_thread;
static atomic_t stress_running;
static atomic_t stress_stop;
static uint32_t stress_duration_ms;

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return ((uint16_t)(r >> 3) << 11) | ((uint16_t)(g >> 2) << 5) | (b >> 3);
}

static int write_full_frame(void)
{
	struct display_buffer_descriptor desc = {
		.buf_size = sizeof(pattern),
		.width = PANEL_WIDTH,
		.height = PANEL_HEIGHT,
		.pitch = PANEL_WIDTH,
		.frame_incomplete = false,
	};

	return display_write(display, 0, 0, &desc, pattern);
}

static int cmd_partial(const struct shell *sh, size_t argc, char **argv)
{
	struct display_buffer_descriptor desc = {
		.buf_size = sizeof(tile),
		.width = 64,
		.height = 64,
		.pitch = 64,
		.frame_incomplete = false,
	};

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (size_t i = 0U; i < ARRAY_SIZE(tile); i++) {
		tile[i] = 0xf800U;
	}

	for (uint16_t x = 0U; x + 64U <= PANEL_WIDTH; x += 64U) {
		int ret = display_write(display, x, (x / 64U) * 64U, &desc, tile);

		if (ret != 0) {
			shell_error(sh, "partial write at x=%u failed: %d", x, ret);
			return ret;
		}
		k_msleep(20);
	}
	shell_print(sh, "partial writes completed");
	return 0;
}

static int cmd_stats(const struct shell *sh, size_t argc, char **argv)
{
	struct suniv_display_stats stats;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (suniv_display_get_stats(display, &stats) != 0) {
		shell_error(sh, "display stats unavailable");
		return -ENODEV;
	}
	shell_print(sh, "frames=%u swaps=%u vsync=%u vsync_timeouts=%u "
		    "debe_load_timeouts=%u frame_drops=%u dma_copies=%u "
		    "dma_fallbacks=%u front=%u back=%u brightness=%u blanked=%d",
		    stats.frame_count, stats.swap_count, stats.vsync_count,
		    stats.vsync_timeouts, stats.debe_load_timeouts,
		    stats.frame_drops, stats.dma_copy_count,
		    stats.dma_fallback_count, stats.front, stats.back,
		    stats.brightness, stats.blanked);
	return 0;
}

static int cmd_info(const struct shell *sh, size_t argc, char **argv)
{
	struct display_capabilities caps;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!device_is_ready(display)) {
		shell_error(sh, "display is not ready");
		return -ENODEV;
	}
	display_get_capabilities(display, &caps);
	shell_print(sh, "device: %s", display->name);
	shell_print(sh, "resolution: %ux%u format: RGB565",
		    caps.x_resolution, caps.y_resolution);
	shell_print(sh, "framebuffer: %p", display_get_framebuffer(display));
	return 0;
}

static int cmd_bars(const struct shell *sh, size_t argc, char **argv)
{
	static const uint16_t colors[] = {
		0xffff, 0xffe0, 0x07e0, 0x07ff, 0x001f, 0xf81f, 0x0000
	};

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	for (uint16_t y = 0U; y < PANEL_HEIGHT; y++) {
		for (uint16_t x = 0U; x < PANEL_WIDTH; x++) {
			uint16_t bar = (x * ARRAY_SIZE(colors)) / PANEL_WIDTH;

			pattern[y * PANEL_WIDTH + x] = colors[bar];
		}
	}
	int ret = write_full_frame();

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "colour bars written");
	return 0;
}

static int cmd_solid(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long color;

	if (argc != 2U) {
		shell_error(sh, "usage: display_test solid <rgb565-hex>");
		return -EINVAL;
	}
	color = strtoul(argv[1], &end, 16);
	if (end == argv[1] || *end != '\0' || color > 0xffffUL) {
		shell_error(sh, "invalid RGB565 value: %s", argv[1]);
		return -EINVAL;
	}
	for (size_t i = 0U; i < ARRAY_SIZE(pattern); i++) {
		pattern[i] = (uint16_t)color;
	}
	int ret = write_full_frame();

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "solid 0x%04lx written", color);
	return 0;
}

static int cmd_color(const struct shell *sh, size_t argc, char **argv)
{
	if (argc != 4U) {
		shell_error(sh, "usage: display_test color <r> <g> <b>");
		return -EINVAL;
	}
	uint16_t color = rgb565((uint8_t)atoi(argv[1]), (uint8_t)atoi(argv[2]),
				(uint8_t)atoi(argv[3]));

	for (size_t i = 0U; i < ARRAY_SIZE(pattern); i++) {
		pattern[i] = color;
	}
	int ret = write_full_frame();

	if (ret != 0) {
		shell_error(sh, "display_write failed: %d", ret);
		return ret;
	}
	shell_print(sh, "RGB(%s,%s,%s) -> 0x%04x", argv[1], argv[2], argv[3], color);
	return 0;
}

static int cmd_brightness(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long value;
	int ret;

	if (argc != 2U) {
		shell_error(sh, "usage: display_test brightness <0..255>");
		return -EINVAL;
	}
	value = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || value > 255UL) {
		shell_error(sh, "invalid brightness: %s", argv[1]);
		return -EINVAL;
	}
	ret = display_set_brightness(display, (uint8_t)value);
	if (ret != 0) {
		shell_error(sh, "set_brightness failed: %d", ret);
		return ret;
	}
	shell_print(sh, "brightness: %lu", value);
	return 0;
}

static int cmd_blank(const struct shell *sh, size_t argc, char **argv)
{
	bool on;
	int ret;

	if (argc != 2U || (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
		shell_error(sh, "usage: display_test blank <on|off>");
		return -EINVAL;
	}
	on = strcmp(argv[1], "on") == 0;
	ret = on ? display_blanking_on(display) : display_blanking_off(display);
	if (ret != 0) {
		shell_error(sh, "blanking failed: %d", ret);
		return ret;
	}
	shell_print(sh, "blanking %s", on ? "on" : "off");
	return 0;
}

static void stress_worker(void *p1, void *p2, void *p3)
{
	static const uint16_t colors[] = { 0xf800U, 0x07e0U, 0x001fU, 0xffffU };
	int64_t end = k_uptime_get() + stress_duration_ms;
	uint32_t i = 0U;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (!atomic_get(&stress_stop) && k_uptime_get() < end) {
		uint16_t color = colors[i++ % ARRAY_SIZE(colors)];

		for (size_t j = 0U; j < ARRAY_SIZE(pattern); j++) {
			pattern[j] = color;
		}
		int ret = write_full_frame();

		if (ret != 0) {
			printk("stress write failed: %d\n", ret);
		}
		k_msleep(5);
	}
	atomic_set(&stress_running, 0);
}

static int cmd_read(const struct shell *sh, size_t argc, char **argv)
{
	struct display_buffer_descriptor desc = {
		.buf_size = 4U * sizeof(uint16_t),
		.width = 2U,
		.height = 2U,
		.pitch = 2U,
		.frame_incomplete = false,
	};
	uint16_t pixels[4];
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	ret = display_read(display, 0U, 0U, &desc, pixels);
	if (ret != 0) {
		shell_error(sh, "read failed: %d", ret);
		return ret;
	}
	shell_print(sh, "pixels: %04x %04x %04x %04x",
		    pixels[0], pixels[1], pixels[2], pixels[3]);
	return 0;
}

static int cmd_stress(const struct shell *sh, size_t argc, char **argv)
{
	char *end = NULL;
	unsigned long ms;

	if (argc != 2U) {
		shell_error(sh, "usage: display_test stress <ms>");
		return -EINVAL;
	}
	ms = strtoul(argv[1], &end, 0);
	if (end == argv[1] || *end != '\0' || ms < 100UL || ms > 60000UL) {
		shell_error(sh, "invalid stress duration");
		return -EINVAL;
	}
	if (atomic_cas(&stress_running, 0, 1) == false) {
		shell_error(sh, "stress already running");
		return -EBUSY;
	}
	stress_duration_ms = (uint32_t)ms;
	atomic_set(&stress_stop, 0);
	k_thread_create(&stress_thread, stress_stack,
			K_THREAD_STACK_SIZEOF(stress_stack), stress_worker,
			NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	shell_print(sh, "stress started for %lu ms", ms);
	return 0;
}

static int cmd_clear(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	int ret = display_clear(display);

	if (ret != 0) {
		shell_error(sh, "clear failed: %d", ret);
		return ret;
	}
	shell_print(sh, "cleared");
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(display_test_cmds,
	SHELL_CMD(info, NULL, "Show display capabilities", cmd_info),
	SHELL_CMD(stats, NULL, "Show VSYNC/frame counters", cmd_stats),
	SHELL_CMD(bars, NULL, "Draw RGB565 colour bars", cmd_bars),
	SHELL_CMD(partial, NULL, "Write 64x64 partial updates", cmd_partial),
	SHELL_CMD_ARG(solid, NULL, "Fill with RGB565: solid <hex>", cmd_solid, 2, 0),
	SHELL_CMD_ARG(color, NULL, "Fill with RGB: color <r> <g> <b>", cmd_color, 4, 0),
	SHELL_CMD_ARG(brightness, NULL, "Set brightness: brightness <0..255>",
		      cmd_brightness, 2, 0),
	SHELL_CMD_ARG(blank, NULL, "Blanking: blank <on|off>", cmd_blank, 2, 0),
	SHELL_CMD_ARG(stress, NULL, "Continuous full-frame refresh: stress <ms>",
		      cmd_stress, 2, 0),
	SHELL_CMD(read, NULL, "Read a 2x2 pixel block", cmd_read),
	SHELL_CMD(clear, NULL, "Clear the screen", cmd_clear),
	SHELL_SUBCMD_SET_END
);

SHELL_CMD_REGISTER(display_test, &display_test_cmds,
		   "Suniv RGB display test", NULL);

int main(void)
{
	printk("Suniv RGB display test\n");
	printk("Commands: display_test info|stats|bars|partial|solid|color|brightness|blank|stress|read|clear\n");

	if (!device_is_ready(display)) {
		printk("display is not ready\n");
		return 0;
	}
	/* Zephyr display drivers start blanked.  Keep it blanked while the
	 * initial frame is written so content retention can be checked. */
	for (size_t i = 0U; i < ARRAY_SIZE(pattern); i++) {
		pattern[i] = 0x0000U;
	}
	(void)write_full_frame();
	printk("black frame written while blanked; use display_test blank off\n");
	return 0;
}
