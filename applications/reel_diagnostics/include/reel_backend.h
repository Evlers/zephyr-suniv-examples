/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics hardware backend.
 *
 * This header is the only interface used by the `reel` shell command and by
 * the LVGL adapter.
 * The CLI contains no device access; every operation below is implemented in
 * the application backend.
 *
 * Availability model
 * ------------------
 * Availability is computed live from the build configuration, devicetree and
 * device_is_ready().  It is never cached and never assumed:
 *
 *   REEL_AVAIL_READY        driver built, devicetree node enabled, device ready
 *   REEL_AVAIL_DISABLED     capability compiled out of this build
 *                           (for example no USB stack selected)
 *   REEL_AVAIL_NO_DEVICE    devicetree node missing/disabled or device not ready
 *   REEL_AVAIL_UNSUPPORTED  no driver, binding or documented wiring exists in
 *                           this workspace (ESP32-C3, CVBS, CSI)
 *
 * A capability that is not READY is never reported as PASS by the self-test;
 * it produces SKIP with the availability reason instead.
 *
 * Units
 * -----
 * voltage uV, current uA, capacity uAh, temperature mC, time ms, frequency Hz,
 * brightness 0..255, panel coordinates pixels, storage offsets bytes and
 * TF sectors 512 bytes unless reported otherwise.
 *
 * Blocking, asynchronous and stop semantics
 * -----------------------------------------
 * All functions are synchronous unless documented otherwise.
 *   - reel_audio_tone() blocks for the requested duration and always stops the
 *     codec stream (DAC and amplifier) before returning; no stream is left
 *     running.
 *   - reel_dma_copy_test() blocks until the transfer completes or times out;
 *     the channel is idle on return.
 *   - reel_touch_read() waits up to timeout_ms for a queued input event.  The
 *     input callback itself never blocks and only copies events into a fixed
 *     queue.
 *   - display, storage and PMIC calls complete before returning.
 * Concurrent audio and DMA tests are rejected with -EBUSY rather than
 * overlapping DMA channel use.
 */

#ifndef REEL_BACKEND_H_
#define REEL_BACKEND_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Hardware capabilities exposed by the board. */
enum reel_cap_id {
	REEL_CAP_DISPLAY,
	REEL_CAP_BACKLIGHT,
	REEL_CAP_TOUCH,
	REEL_CAP_AUDIO,
	REEL_CAP_STORAGE_NOR,
	REEL_CAP_STORAGE_TF,
	REEL_CAP_USB_DEVICE,
	REEL_CAP_USB_HOST,
	REEL_CAP_ESP32_C3,
	REEL_CAP_VIDEO_CVBS,
	REEL_CAP_VIDEO_CSI,
	REEL_CAP_UART2,
	REEL_CAP_TWI0,
	REEL_CAP_DMA,
	REEL_CAP_GPIO,
	REEL_CAP_PMIC,
	REEL_CAP_COUNT,
};

/** Availability of one capability. */
enum reel_avail {
	REEL_AVAIL_READY,
	REEL_AVAIL_DISABLED,
	REEL_AVAIL_NO_DEVICE,
	REEL_AVAIL_UNSUPPORTED,
};

/** Live capability description.  All pointers are static strings. */
struct reel_cap_info {
	/** Stable short name, for example "display". */
	const char *name;
	/** Current availability. */
	enum reel_avail avail;
	/** Why the capability is not ready; NULL when READY. */
	const char *reason;
	/** Device name when a device backs the capability; may be NULL. */
	const char *device;
};

/** Return the live description of one capability. */
struct reel_cap_info reel_cap_info(enum reel_cap_id id);

/** Verdict of one test item. */
enum reel_test_verdict {
	REEL_TEST_PASS,
	REEL_TEST_SKIP,
	REEL_TEST_FAIL,
};

/** Result of one test item. */
struct reel_test_result {
	enum reel_test_verdict verdict;
	/** 0 for PASS, the skipping errno for SKIP, the failure errno for FAIL. */
	int err;
	/** Static detail string, may be NULL. */
	const char *detail;
};

/** Aggregated self-test counters. */
struct reel_test_summary {
	uint32_t passed;
	uint32_t failed;
	uint32_t skipped;
};

/** Report callback for one capability-level self-test result. */
typedef void (*reel_test_report_fn)(enum reel_cap_id id,
				    const struct reel_test_result *result,
				    void *user);

/** Report callback for one detailed PMIC self-test item. */
typedef void (*reel_item_report_fn)(const char *item, int ret, void *user);

/** Initialize the backend.  Called once from main before the shell runs. */
void reel_backend_init(void);

/**
 * Run the safe capability self-test.
 *
 * Only read-only or self-contained checks run here: identity reads, API
 * cross-checks, a memory-to-memory DMA copy and a display read.  No PMIC
 * register is written, no OTG is enabled, no storage is written and no
 * physical input is required.  Playback, touch injection and TX tests stay
 * behind their explicit commands.
 *
 * @param fn      report callback, may be NULL
 * @param user    opaque pointer passed to the callback
 * @param summary optional counters, may be NULL
 *
 * @return number of failed capabilities (0 means no failures)
 */
int reel_selftest_run(reel_test_report_fn fn, void *user,
		      struct reel_test_summary *summary);

/* The controlled variant can stop between safe capability checks. */
int reel_selftest_run_controlled(reel_test_report_fn report, bool (*stop)(void *),
                                 void *user, struct reel_test_summary *summary);

/* ------------------------------------------------------------------------- */
/* Display and backlight                                                     */
/* ------------------------------------------------------------------------- */

struct reel_display_info {
	uint16_t width;
	uint16_t height;
	uint8_t bytes_per_pixel;
	uint8_t brightness;
	bool blanked;
};

struct reel_display_stats {
	uint32_t frames;
	uint32_t swaps;
	uint32_t vsync;
	uint32_t vsync_timeouts;
	uint32_t debe_load_timeouts;
	uint32_t frame_drops;
	uint32_t dma_copies;
	uint32_t dma_fallbacks;
	bool blanked;
};

int reel_display_get_info(struct reel_display_info *out);
int reel_display_get_stats(struct reel_display_stats *out);

/**
 * Fill the whole panel with one RGB colour.
 *
 * The frame is built in the active framebuffer format and written with
 * display_write().  The panel is unblanked so the result is visible.  The
 * call blocks until the frame has been queued; scanout continues on VSYNC.
 */
int reel_display_fill(uint8_t r, uint8_t g, uint8_t b);

/** Draw the colour-bar pattern (diagnostic; no pass/fail from software). */
int reel_display_fill_bars(void);

/**
 * Read a small rectangle from the framebuffer in the native format.
 *
 * @param x,y     top-left corner in pixels
 * @param w,h     size in pixels
 * @param buf     destination, at least w*h*bytes_per_pixel bytes
 * @param len     size of buf in bytes
 */
int reel_display_read(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
		      uint8_t *buf, size_t len);

/** Set backlight brightness, 0..255. */
int reel_display_set_brightness(uint8_t brightness);

/** Blank (on) or unblank (off) the panel. */
int reel_display_blank(bool on);

/* Reserve scanout for LVGL while leaving readback and backlight available. */
void reel_display_set_ui_active(bool active);

/* ------------------------------------------------------------------------- */
/* Touch                                                                     */
/* ------------------------------------------------------------------------- */

/** One touch event in application coordinates. */
struct reel_touch_event {
	uint8_t type;  /**< INPUT_EV_ABS or INPUT_EV_KEY */
	uint16_t code; /**< INPUT_ABS_X/Y or INPUT_BTN_TOUCH */
	int32_t value; /**< pixel coordinate or 0/1 */
	int64_t timestamp_ms;
};

struct reel_touch_status {
	uint32_t events;
	uint32_t presses;
	bool pressed;
	uint16_t last_x;
	uint16_t last_y;
	int64_t last_event_ms;
};

void reel_touch_get_status(struct reel_touch_status *out);

/**
 * Wait for the next queued touch event.
 *
 * @param timeout_ms 0 for non-blocking, otherwise the wait limit
 *
 * @retval 0      event copied
 * @retval -EAGAIN timeout or empty queue
 * @retval -ENOTSUP touch capability unavailable
 */
int reel_touch_read(struct reel_touch_event *ev, uint32_t timeout_ms);

/* ------------------------------------------------------------------------- */
/* Audio                                                                     */
/* ------------------------------------------------------------------------- */

struct reel_audio_info {
	bool codec_ready;
	bool running;
	uint32_t tx_blocks;
	uint32_t rx_blocks;
	uint32_t tx_errors;
	uint32_t rx_errors;
	uint16_t loop_rx_peak;
	uint16_t loop_tx_peak;
};

int reel_audio_get_info(struct reel_audio_info *out);

/**
 * Play a sine tone through the internal codec and speaker amplifier.
 *
 * Blocking: configures the codec for 48 kHz stereo, primes two DMA blocks,
 * plays for duration_ms and then stops TX and the output stage before
 * returning.  A second concurrent call returns -EBUSY.
 *
 * @param freq_hz      tone frequency, 100..4000 Hz
 * @param duration_ms  100..2000 ms
 */
int reel_audio_tone(uint16_t freq_hz, uint32_t duration_ms);

/* Diagnostic player uses a bounded tone and optionally stops on request. */
int reel_audio_tone_controlled(uint16_t freq_hz, uint32_t duration_ms, uint8_t level,
                               bool (*stop)(void *), void *user);

/* A bounded microphone-to-speaker test. Progress receives a 0..100 peak level. */
int reel_audio_loopback(uint32_t duration_ms, uint8_t level, bool (*stop)(void *),
			void (*progress)(uint8_t peak, void *), void *user);

/* ------------------------------------------------------------------------- */
/* Storage                                                                   */
/* ------------------------------------------------------------------------- */

struct reel_storage_info {
	uint32_t sector_count;
	uint32_t sector_size;
	uint64_t size_bytes;
};

/** SPI NOR geometry from the flash driver (read-only). */
int reel_nor_get_info(struct reel_storage_info *out);

/** Read from SPI NOR at a byte offset (read-only). */
int reel_nor_read(uint32_t offset, void *buf, size_t len);

/**
 * TF card geometry.
 *
 * Returns -ENODEV when no card answers; the SDHC controller being ready does
 * not imply a card is present.
 */
int reel_tf_get_info(struct reel_storage_info *out);

/** Read TF sectors (read-only, sector = 512 bytes). */
int reel_tf_read(uint32_t sector, void *buf, size_t count);

/* ------------------------------------------------------------------------- */
/* USB                                                                       */
/* ------------------------------------------------------------------------- */

enum reel_usb_mode {
	REEL_USB_MODE_NONE,
	REEL_USB_MODE_DEVICE,
	REEL_USB_MODE_HOST,
};

enum reel_usb_storage_medium {
	REEL_USB_STORAGE_NOR,
	REEL_USB_STORAGE_TF,
};

struct reel_usb_info {
	enum reel_usb_mode mode;
	bool controller_ready;
	bool stack_ready;
	bool enumerated;
	bool otg_power;
	bool otg_power_valid;
	bool external_vbus;
	const char *controller;
	uint64_t capacity_bytes;

	/* USB device storage (MSC) state. */
	enum reel_usb_storage_medium storage_selected;
	bool storage_sharing;
	bool storage_ready;
	bool storage_mounted;
	bool storage_host;
	const char *storage_media;
	const char *storage_reason;
};

int reel_usb_get_info(struct reel_usb_info *out);
int reel_usb_init(void);
int reel_usb_test(void);

/** Change the active FAT/MSC medium. Returns -EBUSY while exported to a host. */
int reel_usb_storage_select(enum reel_usb_storage_medium medium);
int reel_usb_storage_mount(void);
int reel_usb_storage_unmount(void);
int reel_usb_storage_format(void);
int reel_usb_device_set_enabled(bool enable);

/** Turn the host-mode BQ24259 OTG boost on or off. */
int reel_usb_set_otg_power(bool enable);

/* ------------------------------------------------------------------------- */
/* Buses, DMA and GPIO                                                       */
/* ------------------------------------------------------------------------- */

struct reel_uart_info {
	uint32_t baudrate;
	uint8_t data_bits;
	uint8_t stop_bits;
	uint8_t parity;
};

int reel_uart2_get_info(struct reel_uart_info *out);

/** Scan 7-bit addresses 0x08..0x77 with a zero-length write probe. */
int reel_i2c_scan(uint8_t *addrs, size_t capacity, size_t *count);

struct reel_i2c_presence {
	bool charger;
	bool fuel_gauge;
	bool touch;
};

/** Probe the known board devices with read-only register accesses. */
int reel_i2c_probe_board(struct reel_i2c_presence *out);

struct reel_dma_test_result {
	size_t bytes;
	uint32_t elapsed_ms;
};

/** Memory-to-memory copy test; blocks until the transfer completes. */
int reel_dma_copy_test(size_t bytes, struct reel_dma_test_result *out);

struct reel_gpio_info {
	/** Bit n set when gpioa + n is ready (bit 0 = PA, bit 5 = PF). */
	uint8_t banks_ready;
	/** Raw PE4 level: false with an inserted card (active-low CD). */
	bool card_detect;
	/** Raw PE3 level: shared BQ24259/MAX17055 power interrupt. */
	bool pwr_int;
	/** Raw PE10 level: GT911 interrupt. */
	bool touch_int;
};

/**
 * GPIO bank readiness and raw board input levels.
 *
 * The levels are read-only snapshots; they are not debounced and are not used
 * as pass/fail criteria.
 */
int reel_gpio_get_info(struct reel_gpio_info *out);

/* ------------------------------------------------------------------------- */
/* PMIC: BQ24259 charger and MAX17055 fuel gauge (read-only)                 */
/* ------------------------------------------------------------------------- */

enum reel_charger_online {
	REEL_CHARGER_OFFLINE,
	REEL_CHARGER_FIXED,
	REEL_CHARGER_PROGRAMMABLE,
	REEL_CHARGER_ONLINE_UNKNOWN,
};

enum reel_charger_state {
	REEL_CHARGER_DISCHARGING,
	REEL_CHARGER_CHARGING,
	REEL_CHARGER_NOT_CHARGING,
	REEL_CHARGER_FULL,
	REEL_CHARGER_STATE_UNKNOWN,
};

struct reel_charger_info {
	enum reel_charger_online online;
	enum reel_charger_state state;
	uint8_t charge_type; /**< charger_charge_type value */
	uint8_t health;      /**< charger_health value */
	uint32_t const_charge_current_ua;
	uint32_t precharge_current_ua;
	uint32_t charge_term_current_ua;
	uint32_t const_charge_voltage_uv;
	uint32_t input_current_limit_ua;
	bool input_current_limit_valid;
	uint32_t input_voltage_limit_uv;
	bool input_voltage_limit_valid;
	uint32_t watchdog_ms;
	bool otg_enabled;
	bool otg_valid;
	uint32_t boost_uv;
	uint32_t boost_limit_ua;
	uint8_t input_source;
	bool power_good;
	bool in_dpm;
	bool thermal_regulation;
	bool system_min_regulation;
	bool system_status_valid;
	uint32_t sys_uv;
	bool batfet_enabled;
	bool batfet_valid;
	bool fault_valid;
	uint8_t latched_fault;
	uint8_t current_fault;
};

int reel_charger_get_info(struct reel_charger_info *out);
int reel_charger_set_enabled(bool enabled);
int reel_charger_get_policy(uint16_t property, bool boolean, int32_t *value);
int reel_charger_set_policy(uint16_t property, bool boolean, int32_t value);
int reel_charger_boost_limit(bool set, int32_t *ua);

/** Read one BQ24259 register (read-only; register 09h is excluded here). */
int reel_charger_read_reg(uint8_t reg, uint8_t *value);

/**
 * Read the latched/current fault pair.
 *
 * Reading register 09h clears its latch; this is a diagnostic side effect,
 * not a configuration write.  The read-only build disables it (-EROFS).
 */
int reel_charger_read_faults(uint8_t *latched, uint8_t *current);
int reel_charger_test_otg(void);

/** Read or control the BQ24259 battery FET (ship mode when disabled). */
int reel_batfet_get(bool *enabled);
int reel_batfet_set(bool enable);

#define REEL_POWER_RAIL_COUNT 4
struct reel_power_rail {
	uint16_t nominal_mv;
	bool enable_requested;
};

int reel_ea3056_get_rails(struct reel_power_rail rails[REEL_POWER_RAIL_COUNT]);
int reel_ea3056_set_rail(unsigned int index, uint32_t voltage_uv, int32_t *actual_uv);

/** Read-only BQ24259 self-test: identity, props and DT limit cross-checks. */
int reel_charger_selftest(reel_item_report_fn fn, void *user,
			  struct reel_test_summary *summary);

struct reel_fg_info {
	uint16_t device_name;
	uint16_t status;
	uint16_t fstat;
	int32_t voltage_uv;
	int32_t current_ua;
	int32_t avg_current_ua;
	int32_t temperature_mc;
	int32_t die_temperature_mc;
	bool die_temperature_valid;
	uint16_t relative_soc_pct;
	uint32_t remaining_capacity_uah;
	uint32_t full_capacity_uah;
	uint32_t design_capacity_uah;
	uint32_t runtime_to_empty_min;
	uint32_t runtime_to_full_min;
	bool runtime_to_empty_valid;
	bool runtime_to_full_valid;
	uint16_t cycle_count;
	bool present;
	bool por;
	bool data_ready;
	bool external_thermistor;
};

int reel_fg_get_info(struct reel_fg_info *out);

/** Read one MAX17055 register (read-only, 16-bit little-endian). */
int reel_fg_read_reg(uint8_t reg, uint16_t *value);

/** Read-only MAX17055 self-test with register/API cross-checks. */
int reel_fg_selftest(reel_item_report_fn fn, void *user,
		     struct reel_test_summary *summary);

#ifdef __cplusplus
}
#endif

#endif /* REEL_BACKEND_H_ */
