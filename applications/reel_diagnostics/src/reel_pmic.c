/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * PMIC diagnostics for BQ24259, MAX17055 and the short guarded OTG test.
 * Reading REG09 uses the charger's locked two-read sequence.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/charger.h>
#include <zephyr/drivers/charger/bq24259.h>
#include <zephyr/drivers/fuel_gauge.h>
#include <zephyr/drivers/fuel_gauge/max17055.h>
#include <zephyr/drivers/mfd/bq24259.h>
#include <zephyr/drivers/regulator.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include "reel_backend.h"
#include "reel_internal.h"

#if IS_ENABLED(CONFIG_CHARGER_BQ24259) && IS_ENABLED(CONFIG_REGULATOR_BQ24259) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(bq24259_charger), okay) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(bq24259_otg), okay)
#define REEL_HAS_CHARGER 1
#define CHARGER_NODE DT_NODELABEL(bq24259_charger)
static const struct device *const charger_dev = DEVICE_DT_GET(CHARGER_NODE);
static const struct device *const bq_mfd = DEVICE_DT_GET(DT_NODELABEL(bq24259));
static const struct device *const bq_otg = DEVICE_DT_GET(DT_NODELABEL(bq24259_otg));
static const struct device *const bq_batfet = DEVICE_DT_GET(DT_NODELABEL(bq24259_batfet));
#else
#define REEL_HAS_CHARGER 0
#endif

#if IS_ENABLED(CONFIG_FUEL_GAUGE_MAX17055) && \
	DT_NODE_HAS_STATUS(DT_NODELABEL(max17055), okay)
#define REEL_HAS_FG 1
#define FG_NODE DT_NODELABEL(max17055)
static const struct device *const fg_dev = DEVICE_DT_GET(FG_NODE);
static const struct i2c_dt_spec fg_i2c = I2C_DT_SPEC_GET(FG_NODE);

#define FG_SENSE_UOHM DT_PROP(FG_NODE, sense_resistor_micro_ohms)
#define FG_DESIGN_MAH DT_PROP(FG_NODE, design_capacity_mah)
#define FG_DESIGN_MV DT_PROP(FG_NODE, design_voltage_mv)
#define FG_EMPTY_MV DT_PROP(FG_NODE, empty_voltage_mv)
#define FG_RECOVERY_MV DT_PROP(FG_NODE, recovery_voltage_mv)
#define FG_CHARGE_MV DT_PROP(FG_NODE, charge_voltage_mv)
#define FG_TERM_UA DT_PROP(FG_NODE, charge_term_current_ua)
#define FG_FULLSOC_PCT DT_PROP(FG_NODE, full_soc_threshold_percent)
#define FG_MODEL_ID DT_PROP(FG_NODE, model_id)
#define FG_EXTERNAL_NTC DT_PROP(FG_NODE, external_thermistor)
#define FG_HAS_ALERT_GPIO DT_NODE_HAS_PROP(FG_NODE, alert_gpios)
#else
#define REEL_HAS_FG 0
#endif

void reel_cap_pmic(struct reel_cap_info *cap)
{
	*cap = (struct reel_cap_info){ .name = "pmic" };

	if (!IS_ENABLED(CONFIG_CHARGER_BQ24259) && \
	    !IS_ENABLED(CONFIG_FUEL_GAUGE_MAX17055)) {
		cap->avail = REEL_AVAIL_DISABLED;
		cap->reason = "charger and fuel gauge drivers not enabled";
		return;
	}

#if REEL_HAS_CHARGER
	bool charger_ready = device_is_ready(charger_dev);
#else
	bool charger_ready = false;
#endif
#if REEL_HAS_FG
	bool fg_ready = device_is_ready(fg_dev);
#else
	bool fg_ready = false;
#endif

	if (!charger_ready && !fg_ready) {
		cap->avail = REEL_AVAIL_NO_DEVICE;
		cap->reason = "charger and fuel gauge devices not ready";
		return;
	}

	cap->avail = REEL_AVAIL_READY;
	cap->device = "bq24259 + max17055";
	if (!charger_ready || !fg_ready) {
		cap->reason = "one PMIC device not ready";
	}
}

/* ------------------------------------------------------------------------- */
/* BQ24259                                                                   */
/* ------------------------------------------------------------------------- */

static void report_item(reel_item_report_fn fn, void *user,
			struct reel_test_summary *summary, const char *item,
			int ret)
{
	if (fn != NULL) {
		fn(item, ret, user);
	}
	if (summary != NULL) {
		if (ret == 0) {
			summary->passed++;
		} else if (ret == -ENODATA || ret == -ENOTSUP) {
			summary->skipped++;
		} else {
			summary->failed++;
		}
	}
}

int reel_charger_get_info(struct reel_charger_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

	*out = (struct reel_charger_info){0};

#if REEL_HAS_CHARGER
	union charger_propval val;
	struct bq24259_system_status system;
	int32_t voltage_uv;
	int32_t limit_ua;
	int ret;

	if (!device_is_ready(charger_dev)) {
		return -ENODEV;
	}

	ret = charger_get_prop(charger_dev, CHARGER_PROP_ONLINE, &val);
	if (ret != 0) {
		return ret;
	}
	switch (val.online) {
	case CHARGER_ONLINE_OFFLINE:
		out->online = REEL_CHARGER_OFFLINE;
		break;
	case CHARGER_ONLINE_FIXED:
		out->online = REEL_CHARGER_FIXED;
		break;
	case CHARGER_ONLINE_PROGRAMMABLE:
		out->online = REEL_CHARGER_PROGRAMMABLE;
		break;
	default:
		out->online = REEL_CHARGER_ONLINE_UNKNOWN;
		break;
	}

	ret = charger_get_prop(charger_dev, CHARGER_PROP_STATUS, &val);
	if (ret != 0) {
		return ret;
	}
	switch (val.status) {
	case CHARGER_STATUS_DISCHARGING:
		out->state = REEL_CHARGER_DISCHARGING;
		break;
	case CHARGER_STATUS_CHARGING:
		out->state = REEL_CHARGER_CHARGING;
		break;
	case CHARGER_STATUS_NOT_CHARGING:
		out->state = REEL_CHARGER_NOT_CHARGING;
		break;
	case CHARGER_STATUS_FULL:
		out->state = REEL_CHARGER_FULL;
		break;
	default:
		out->state = REEL_CHARGER_STATE_UNKNOWN;
		break;
	}

	if (charger_get_prop(charger_dev, CHARGER_PROP_CHARGE_TYPE, &val) == 0) {
		out->charge_type = (uint8_t)val.charge_type;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_HEALTH, &val) == 0) {
		out->health = (uint8_t)val.health;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_CONSTANT_CHARGE_CURRENT_UA,
			     &val) == 0) {
		out->const_charge_current_ua = val.const_charge_current_ua;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_PRECHARGE_CURRENT_UA,
			     &val) == 0) {
		out->precharge_current_ua = val.precharge_current_ua;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_CHARGE_TERM_CURRENT_UA,
			     &val) == 0) {
		out->charge_term_current_ua = val.charge_term_current_ua;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_CONSTANT_CHARGE_VOLTAGE_UV,
			     &val) == 0) {
		out->const_charge_voltage_uv = val.const_charge_voltage_uv;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_INPUT_REGULATION_CURRENT_UA,
			     &val) == 0) {
		out->input_current_limit_ua = val.input_current_regulation_current_ua;
		out->input_current_limit_valid = true;
	}
	if (charger_get_prop(charger_dev, CHARGER_PROP_INPUT_REGULATION_VOLTAGE_UV,
			     &val) == 0) {
		out->input_voltage_limit_uv = val.input_voltage_regulation_voltage_uv;
		out->input_voltage_limit_valid = true;
	}
	if (charger_get_prop(charger_dev, BQ24259_PROP_WATCHDOG_TIMEOUT_MS,
			     &val) == 0) {
		out->watchdog_ms = val.custom_uint;
	}
	if (bq24259_get_system_status(charger_dev, &system) == 0) {
		out->input_source = system.input_source;
		out->power_good = system.power_good;
		out->in_dpm = system.in_dpm;
		out->thermal_regulation = system.thermal_regulation;
		out->system_min_regulation = system.system_min_regulation;
		out->system_status_valid = true;
	}

	if (reel_charger_otg_get(&out->otg_enabled) == 0) {
		out->otg_valid = true;
	}
	if (regulator_get_voltage(bq_otg, &voltage_uv) == 0) {
		out->boost_uv = (uint32_t)voltage_uv;
	}
	if (reel_charger_boost_limit(false, &limit_ua) == 0) {
		out->boost_limit_ua = limit_ua;
	}
	(void)bq24259_get_system_min_voltage(bq_mfd, &out->sys_uv);
	if (reel_batfet_get(&out->batfet_enabled) == 0) {
		out->batfet_valid = true;
	}
	out->fault_valid = bq24259_get_last_fault(charger_dev, &out->latched_fault,
						 &out->current_fault) == 0;
	return 0;
#else
	return -ENOTSUP;
#endif
}

int reel_charger_set_enabled(bool enabled)
{
#if REEL_HAS_CHARGER
	if (!device_is_ready(charger_dev)) {
		return -ENODEV;
	}

	return charger_charge_enable(charger_dev, enabled);
#else
	ARG_UNUSED(enabled);
	return -ENOTSUP;
#endif
}

int reel_charger_get_policy(uint16_t property, bool boolean, int32_t *value)
{
#if REEL_HAS_CHARGER
	union charger_propval val;
	int ret;

	if (!device_is_ready(charger_dev)) {
		return -ENODEV;
	}

	ret = charger_get_prop(charger_dev, property, &val);
	if (ret == 0) {
		*value = boolean ? val.custom_bool : val.custom_int;
	}

	return ret;
#else
	ARG_UNUSED(property);
	ARG_UNUSED(boolean);
	ARG_UNUSED(value);
	return -ENOTSUP;
#endif
}

int reel_charger_set_policy(uint16_t property, bool boolean, int32_t value)
{
#if REEL_HAS_CHARGER
	union charger_propval val;

	if (!device_is_ready(charger_dev)) {
		return -ENODEV;
	}
	if (boolean) {
		if (!IN_RANGE(value, 0, 1)) {
			return -EINVAL;
		}
		val.custom_bool = value != 0;
	} else {
		val.custom_int = value;
	}

	return charger_set_prop(charger_dev, property, &val);
#else
	ARG_UNUSED(property);
	ARG_UNUSED(boolean);
	ARG_UNUSED(value);
	return -ENOTSUP;
#endif
}

int reel_charger_boost_limit(bool set, int32_t *ua)
{
#if REEL_HAS_CHARGER
	if (!device_is_ready(bq_otg)) {
		return -ENODEV;
	}

	return set ? regulator_set_current_limit(bq_otg, *ua, *ua) :
		     regulator_get_current_limit(bq_otg, ua);
#else
	ARG_UNUSED(set);
	ARG_UNUSED(ua);
	return -ENOTSUP;
#endif
}

int reel_charger_read_reg(uint8_t reg, uint8_t *value)
{
#if REEL_HAS_CHARGER
	if (value == NULL || reg == 0x09U) {
		return -EINVAL;
	}
	if (!device_is_ready(charger_dev)) {
		return -ENODEV;
	}

	return bq24259_reg_read(bq_mfd, reg, value);
#else
	ARG_UNUSED(reg);
	ARG_UNUSED(value);
	return -ENOTSUP;
#endif
}

int reel_charger_read_faults(uint8_t *latched, uint8_t *current)
{
#if REEL_HAS_CHARGER
	if (!device_is_ready(charger_dev)) {
		return -ENODEV;
	}

	return bq24259_read_faults(charger_dev, latched, current);
#else
	ARG_UNUSED(latched);
	ARG_UNUSED(current);
	return -ENOTSUP;
#endif
}

int reel_charger_otg_set(bool enable)
{
#if REEL_HAS_CHARGER
	if (IS_ENABLED(CONFIG_CHARGER_BQ24259_READ_ONLY)) {
		return -EROFS;
	}

	return enable ? regulator_enable(bq_otg) : regulator_disable(bq_otg);
#else
	ARG_UNUSED(enable);
	return -ENOTSUP;
#endif
}

int reel_charger_otg_get(bool *enabled)
{
#if REEL_HAS_CHARGER
	if (enabled == NULL) {
		return -EINVAL;
	}
	if (!device_is_ready(bq_otg)) {
		return -ENODEV;
	}

	*enabled = regulator_is_enabled(bq_otg);
	return 0;
#else
	ARG_UNUSED(enabled);
	return -ENOTSUP;
#endif
}

int reel_batfet_get(bool *enabled)
{
#if REEL_HAS_CHARGER
	if (enabled == NULL) {
		return -EINVAL;
	}
	if (!device_is_ready(bq_batfet)) {
		return -ENODEV;
	}

	*enabled = regulator_is_enabled(bq_batfet);
	return 0;
#else
	ARG_UNUSED(enabled);
	return -ENOTSUP;
#endif
}

int reel_batfet_set(bool enable)
{
#if REEL_HAS_CHARGER
	bool current;
	int ret;

	if (IS_ENABLED(CONFIG_CHARGER_BQ24259_READ_ONLY)) {
		return -EROFS;
	}

	ret = reel_batfet_get(&current);
	if (ret != 0) {
		return ret;
	}
	if (current == enable) {
		return 0;
	}

	if (!enable) {
		return regulator_disable(bq_batfet);
	}

	ret = regulator_enable(bq_batfet);
	if (ret == 0) {
		ret = charger_charge_enable(charger_dev, true);
	}

	return ret;
#else
	ARG_UNUSED(enable);
	return -ENOTSUP;
#endif
}

int reel_charger_input_present(bool *present)
{
#if REEL_HAS_CHARGER
	union charger_propval val;
	int ret;

	if (present == NULL) {
		return -EINVAL;
	}

	ret = charger_get_prop(charger_dev, CHARGER_PROP_ONLINE, &val);
	if (ret == 0) {
		*present = val.online != CHARGER_ONLINE_OFFLINE;
	}

	return ret;
#else
	ARG_UNUSED(present);
	return -ENOTSUP;
#endif
}

/* A short boost test is only valid on battery power with no external VBUS. */
int reel_charger_test_otg(void)
{
#if REEL_HAS_CHARGER
	struct reel_fg_info battery;
	bool present;
	bool otg;
	int ret = reel_fg_get_info(&battery);

	if (IS_ENABLED(CONFIG_CHARGER_BQ24259_READ_ONLY)) {
		return -EROFS;
	}
	if (ret || !battery.present) {
		return ret ? ret : -ENODEV;
	}
	if (battery.voltage_uv < CONFIG_REEL_OTG_MIN_BATTERY_MV * 1000) {
		return -EAGAIN;
	}
	ret = reel_charger_input_present(&present);
	if (ret) {
		return ret;
	}
	if (present) {
		return -EBUSY;
	}
	ret = reel_charger_otg_get(&otg);
	if (ret) {
		return ret;
	}
	if (otg) {
		return -EALREADY;
	}
	ret = reel_charger_otg_set(true);
	if (ret) {
		return ret;
	}
	k_msleep(350);
	ret = reel_charger_otg_get(&otg);
	if (ret == 0 && !otg) {
		ret = -EIO;
	}
	for (unsigned attempt = 0; attempt < 3; ++attempt) {
		if (reel_charger_otg_set(false) == 0) {
			return ret;
		}
		k_msleep(10);
	}
	return -ENOTRECOVERABLE;
#else
	return -ENOTSUP;
#endif
}

static int st_true(bool condition)
{
	return condition ? 0 : -EINVAL;
}

static int st_eq_u32(uint32_t actual, uint32_t expected)
{
	return actual == expected ? 0 : -EINVAL;
}

static int st_range_s64(int64_t value, int64_t minimum, int64_t maximum)
{
	return (value >= minimum && value <= maximum) ? 0 : -EINVAL;
}

int reel_charger_selftest(reel_item_report_fn fn, void *user,
			  struct reel_test_summary *summary)
{
#if REEL_HAS_CHARGER
	union charger_propval val;
	uint8_t vendor = 0U;
	int ret;

	if (summary != NULL) {
		*summary = (struct reel_test_summary){0};
	}

	if (!device_is_ready(charger_dev)) {
		report_item(fn, user, summary, "charger device ready", -ENODEV);
		return -ENODEV;
	}
	report_item(fn, user, summary, "charger device ready", 0);

	report_item(fn, user, summary, "vendor register readable",
		    reel_charger_read_reg(0x0aU, &vendor));

	report_item(fn, user, summary, "online readable",
		    charger_get_prop(charger_dev, CHARGER_PROP_ONLINE, &val));
	report_item(fn, user, summary, "status readable",
		    charger_get_prop(charger_dev, CHARGER_PROP_STATUS, &val));
	report_item(fn, user, summary, "charge type readable",
		    charger_get_prop(charger_dev, CHARGER_PROP_CHARGE_TYPE, &val));

	ret = charger_get_prop(charger_dev, CHARGER_PROP_HEALTH, &val);
	/* HEALTH drives a REG09 read in the driver; the read-only build blocks
	 * that (EROFS), so treat it as intentionally unavailable, not failed. */
	report_item(fn, user, summary, "health readable",
		    (ret == -ENOTSUP || ret == -EROFS) ? -ENOTSUP : ret);

	ret = charger_get_prop(charger_dev, CHARGER_PROP_CONSTANT_CHARGE_CURRENT_UA,
			       &val);
	report_item(fn, user, summary, "fast-charge current in 512-2048 mA",
		    ret < 0 ? ret :
			      st_range_s64(val.const_charge_current_ua, 512000,
					   2048000));

	ret = charger_get_prop(charger_dev, CHARGER_PROP_CONSTANT_CHARGE_VOLTAGE_UV,
			       &val);
	report_item(fn, user, summary, "charge voltage in 3504-4400 mV",
		    ret < 0 ? ret :
			      st_range_s64(val.const_charge_voltage_uv, 3504000,
					   4400000));

	ret = charger_get_prop(charger_dev, CHARGER_PROP_PRECHARGE_CURRENT_UA, &val);
	report_item(fn, user, summary, "precharge current in 128-2048 mA",
		    ret < 0 ? ret :
			      st_range_s64(val.precharge_current_ua, 128000,
					   2048000));

	ret = charger_get_prop(charger_dev, CHARGER_PROP_CHARGE_TERM_CURRENT_UA,
			       &val);
	report_item(fn, user, summary, "termination current in 128-2048 mA",
		    ret < 0 ? ret :
			      st_range_s64(val.charge_term_current_ua, 128000,
					   2048000));

	return 0;
#else
	report_item(fn, user, summary, "charger driver not built", -ENOTSUP);
	return -ENOTSUP;
#endif
}

/* ------------------------------------------------------------------------- */
/* MAX17055                                                                  */
/* ------------------------------------------------------------------------- */

#if REEL_HAS_FG
static int fg_read_reg_raw(uint8_t reg, uint16_t *value)
{
	uint8_t buf[2];
	int ret;

	ret = i2c_burst_read_dt(&fg_i2c, reg, buf, sizeof(buf));
	if (ret != 0) {
		return ret;
	}

	*value = sys_get_le16(buf);
	return 0;
}

static int64_t fg_voltage_uv(uint16_t raw)
{
	return ((int64_t)raw * 78125 + 500) / 1000;
}

static int32_t fg_current_ua(uint16_t raw)
{
	int64_t numerator = (int64_t)(int16_t)raw * 1562500;

	if (numerator >= 0) {
		numerator += FG_SENSE_UOHM / 2;
	} else {
		numerator -= FG_SENSE_UOHM / 2;
	}

	return (int32_t)(numerator / FG_SENSE_UOHM);
}

static uint32_t fg_capacity_uah(uint16_t raw)
{
	return (uint32_t)(((uint64_t)raw * 5000000 + FG_SENSE_UOHM / 2) /
			  FG_SENSE_UOHM);
}

static int32_t fg_temp_mc(uint16_t raw)
{
	int64_t numerator = (int64_t)(int16_t)raw * 1000;

	if (numerator >= 0) {
		numerator += 128;
	} else {
		numerator -= 128;
	}

	return (int32_t)(numerator / 256);
}

static uint32_t fg_time_mins(uint16_t raw)
{
	return ((uint32_t)raw * 3U + 16U) / 32U;
}

static uint16_t fg_expected_design_raw(void)
{
	return (uint16_t)(((uint64_t)FG_DESIGN_MAH * FG_SENSE_UOHM + 2500U) /
			  5000U);
}

static uint16_t fg_expected_ichgterm_raw(void)
{
	return (uint16_t)(((uint64_t)FG_TERM_UA * FG_SENSE_UOHM + 781250U) /
			  1562500U);
}

/* Bracket the API with immediate raw reads so a live ADC update cannot
 * turn a correct unit conversion into a spurious self-test failure.
 */
static int fg_check_live(fuel_gauge_prop_t property, uint8_t reg)
{
	for (unsigned attempt = 0; attempt < 3; ++attempt) {
		union fuel_gauge_prop_val val;
		uint16_t before, after;
		int32_t first, last, actual;
		int ret = fg_read_reg_raw(reg, &before);

		ret = ret ? ret : fuel_gauge_get_prop(fg_dev, property, &val);
		ret = ret ? ret : fg_read_reg_raw(reg, &after);
		if (ret) {
			return ret;
		}
		switch (property) {
		case FUEL_GAUGE_VOLTAGE_UV:
			first = fg_voltage_uv(before);
			last = fg_voltage_uv(after);
			actual = val.voltage_uv;
			break;
		case FUEL_GAUGE_TEMPERATURE_DK:
			first = (fg_temp_mc(before) + 273150 + 50) / 100;
			last = (fg_temp_mc(after) + 273150 + 50) / 100;
			actual = val.temperature_dk;
			break;
		case FUEL_GAUGE_CURRENT_UA:
		case FUEL_GAUGE_AVG_CURRENT_UA:
			first = fg_current_ua(before);
			last = fg_current_ua(after);
			actual = property == FUEL_GAUGE_CURRENT_UA ? val.current_ua : val.avg_current_ua;
			break;
		case FUEL_GAUGE_REMAINING_CAPACITY_UAH:
			first = (int32_t)fg_capacity_uah(before);
			last = (int32_t)fg_capacity_uah(after);
			actual = (int32_t)val.remaining_capacity_uah;
			break;
		case FUEL_GAUGE_FULL_CHARGE_CAPACITY_UAH:
			first = (int32_t)fg_capacity_uah(before);
			last = (int32_t)fg_capacity_uah(after);
			actual = (int32_t)val.full_charge_capacity_uah;
			break;
		case FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT:
			first = MIN(before >> 8, 100U);
			last = MIN(after >> 8, 100U);
			actual = val.relative_state_of_charge_pct;
			break;
		case FUEL_GAUGE_RUNTIME_TO_FULL_MINS:
			if (before == UINT16_MAX || after == UINT16_MAX) {
				return -ENODATA;
			}
			first = (int32_t)fg_time_mins(before);
			last = (int32_t)fg_time_mins(after);
			actual = (int32_t)val.runtime_to_full_mins;
			break;
		default:
			return -EINVAL;
		}
		if (actual >= MIN(first, last) && actual <= MAX(first, last)) {
			return 0;
		}
	}
	return -EINVAL;
}

static uint16_t fg_expected_vempty_raw(void)
{
	return (uint16_t)(((FG_EMPTY_MV / 10U) << 7) | (FG_RECOVERY_MV / 40U));
}

static uint16_t fg_expected_fullsoc_raw(void)
{
	return (uint16_t)(((uint16_t)FG_FULLSOC_PCT << 8) | 0x0005U);
}
#endif /* REEL_HAS_FG */

int reel_fg_get_info(struct reel_fg_info *out)
{
	if (out == NULL) {
		return -EINVAL;
	}

	*out = (struct reel_fg_info){0};

#if REEL_HAS_FG
	uint16_t status;
	uint16_t fstat;
	uint16_t config;
	uint16_t vcell;
	uint16_t current;
	uint16_t avg_current;
	uint16_t temp;
	uint16_t repsoc;
	uint16_t repcap;
	uint16_t fullcap;
	uint16_t designcap;
	uint16_t cycles;
	uint16_t tte;
	uint16_t ttf;
	int ret;

	if (!device_is_ready(fg_dev)) {
		return -ENODEV;
	}

	ret = fg_read_reg_raw(MAX17055_REG_DEVNAME, &out->device_name);
	if (ret != 0) {
		return ret;
	}
	ret = fg_read_reg_raw(MAX17055_REG_STATUS, &status);
	if (ret != 0) {
		return ret;
	}
	const struct {
		uint8_t reg;
		uint16_t *value;
	} reads[] = {
		{ MAX17055_REG_FSTAT, &fstat },
		{ MAX17055_REG_CONFIG, &config },
		{ MAX17055_REG_VCELL, &vcell },
		{ MAX17055_REG_CURRENT, &current },
		{ MAX17055_REG_AVG_CURRENT, &avg_current },
		{ MAX17055_REG_TEMP, &temp },
		{ MAX17055_REG_REP_SOC, &repsoc },
		{ MAX17055_REG_REP_CAP, &repcap },
		{ MAX17055_REG_FULLCAP_REP, &fullcap },
		{ MAX17055_REG_DESIGNCAP, &designcap },
		{ MAX17055_REG_CYCLES, &cycles },
		{ MAX17055_REG_TTE, &tte },
		{ MAX17055_REG_TTF, &ttf },
	};

	for (size_t i = 0; i < ARRAY_SIZE(reads); ++i) {
		ret = fg_read_reg_raw(reads[i].reg, reads[i].value);
		if (ret != 0) {
			return ret;
		}
	}

	out->status = status;
	out->fstat = fstat;
	out->voltage_uv = (int32_t)fg_voltage_uv(vcell);
	out->current_ua = fg_current_ua(current);
	out->avg_current_ua = fg_current_ua(avg_current);
	out->temperature_mc = fg_temp_mc(temp);
	out->relative_soc_pct = MIN(repsoc >> 8, 100U);
	out->remaining_capacity_uah = fg_capacity_uah(repcap);
	out->full_capacity_uah = fg_capacity_uah(fullcap);
	out->design_capacity_uah = fg_capacity_uah(designcap);
	out->runtime_to_empty_valid = tte != UINT16_MAX;
	out->runtime_to_empty_min = out->runtime_to_empty_valid ?
				    fg_time_mins(tte) : 0U;
	out->runtime_to_full_valid = ttf != UINT16_MAX;
	out->runtime_to_full_min = out->runtime_to_full_valid ?
				   fg_time_mins(ttf) : 0U;
	out->cycle_count = cycles / 100U;
	out->present = (status & MAX17055_STATUS_BST) == 0U;
	out->por = (status & MAX17055_STATUS_POR) != 0U;
	out->data_ready = (fstat & MAX17055_FSTAT_DNR) == 0U;
	out->external_thermistor = (config & MAX17055_CONFIG_TSEL) != 0U;
	uint16_t die_temp;

	if (out->data_ready && fg_read_reg_raw(MAX17055_REG_DIE_TEMP, &die_temp) == 0) {
		out->die_temperature_mc = fg_temp_mc(die_temp);
		out->die_temperature_valid = out->die_temperature_mc >= -40000 &&
					     out->die_temperature_mc <= 85000;
	}

	return 0;
#else
	return -ENOTSUP;
#endif
}

int reel_fg_read_reg(uint8_t reg, uint16_t *value)
{
#if REEL_HAS_FG
	if (value == NULL) {
		return -EINVAL;
	}

	return fg_read_reg_raw(reg, value);
#else
	ARG_UNUSED(reg);
	ARG_UNUSED(value);
	return -ENOTSUP;
#endif
}

int reel_fg_selftest(reel_item_report_fn fn, void *user,
		     struct reel_test_summary *summary)
{
#if REEL_HAS_FG
	union fuel_gauge_prop_val val;
	uint16_t devname = 0U;
	uint16_t status = 0U;
	uint16_t fstat = 0U;
	uint16_t vcell = 0U;
	uint16_t current = 0U;
	uint16_t avg_current = 0U;
	uint16_t temp = 0U;
	uint16_t repsoc = 0U;
	uint16_t repcap = 0U;
	uint16_t fullcap = 0U;
	uint16_t designcap = 0U;
	uint16_t cycles = 0U;
	uint16_t tte = 0U;
	uint16_t ttf = 0U;
	uint16_t ichgterm = 0U;
	uint16_t vempty = 0U;
	uint16_t fullsoc = 0U;
	uint16_t modelcfg = 0U;
	uint16_t config = 0U;
	uint16_t config2 = 0U;
	uint16_t last_alert = 0U;
	bool present;
	bool por;
	int ret;

	if (summary != NULL) {
		*summary = (struct reel_test_summary){0};
	}

	if (!device_is_ready(fg_dev)) {
		report_item(fn, user, summary, "fuel gauge device ready", -ENODEV);
		return -ENODEV;
	}
	report_item(fn, user, summary, "fuel gauge device ready", 0);

	ret = fg_read_reg_raw(MAX17055_REG_DEVNAME, &devname);
	if (ret != 0) {
		report_item(fn, user, summary, "DevName readable", ret);
		return ret;
	}
	ret = fg_read_reg_raw(MAX17055_REG_STATUS, &status);
	if (ret != 0) {
		report_item(fn, user, summary, "Status readable", ret);
		return ret;
	}
	(void)fg_read_reg_raw(MAX17055_REG_FSTAT, &fstat);
	(void)fg_read_reg_raw(MAX17055_REG_VCELL, &vcell);
	(void)fg_read_reg_raw(MAX17055_REG_CURRENT, &current);
	(void)fg_read_reg_raw(MAX17055_REG_AVG_CURRENT, &avg_current);
	(void)fg_read_reg_raw(MAX17055_REG_TEMP, &temp);
	(void)fg_read_reg_raw(MAX17055_REG_REP_SOC, &repsoc);
	(void)fg_read_reg_raw(MAX17055_REG_REP_CAP, &repcap);
	(void)fg_read_reg_raw(MAX17055_REG_FULLCAP_REP, &fullcap);
	(void)fg_read_reg_raw(MAX17055_REG_DESIGNCAP, &designcap);
	(void)fg_read_reg_raw(MAX17055_REG_CYCLES, &cycles);
	(void)fg_read_reg_raw(MAX17055_REG_TTE, &tte);
	(void)fg_read_reg_raw(MAX17055_REG_TTF, &ttf);
	(void)fg_read_reg_raw(MAX17055_REG_ICHGTERM, &ichgterm);
	(void)fg_read_reg_raw(MAX17055_REG_VEMPTY, &vempty);
	(void)fg_read_reg_raw(MAX17055_REG_FULLSOC_THR, &fullsoc);
	(void)fg_read_reg_raw(MAX17055_REG_MODELCFG, &modelcfg);
	(void)fg_read_reg_raw(MAX17055_REG_CONFIG, &config);
	(void)fg_read_reg_raw(MAX17055_REG_CONFIG2, &config2);

	present = (status & MAX17055_STATUS_BST) == 0U;
	por = (status & MAX17055_STATUS_POR) != 0U;

	report_item(fn, user, summary, "DevName is 0x4010",
		    st_eq_u32(devname, MAX17055_DEVNAME_VALUE));
	report_item(fn, user, summary, "VCell within 2.3-4.9 V",
		    st_range_s64(fg_voltage_uv(vcell), 2300000, 4900000));
	report_item(fn, user, summary, "temperature within -40..85 C",
		    st_range_s64(fg_temp_mc(temp), -40000, 85000));
	report_item(fn, user, summary, "current within +/- full scale",
		    st_range_s64(fg_current_ua(current),
				 -(int64_t)32767 * 1562500 / FG_SENSE_UOHM,
				 (int64_t)32767 * 1562500 / FG_SENSE_UOHM));
	report_item(fn, user, summary, "average current within +/- full scale",
		    st_range_s64(fg_current_ua(avg_current),
				 -(int64_t)32767 * 1562500 / FG_SENSE_UOHM,
				 (int64_t)32767 * 1562500 / FG_SENSE_UOHM));

	report_item(fn, user, summary, "API voltage matches VCell",
		    fg_check_live(FUEL_GAUGE_VOLTAGE_UV, MAX17055_REG_VCELL));
	report_item(fn, user, summary, "API current matches register",
		    fg_check_live(FUEL_GAUGE_CURRENT_UA, MAX17055_REG_CURRENT));
	report_item(fn, user, summary, "API avg current matches register",
		    fg_check_live(FUEL_GAUGE_AVG_CURRENT_UA, MAX17055_REG_AVG_CURRENT));
	report_item(fn, user, summary, "API temperature matches register",
		    fg_check_live(FUEL_GAUGE_TEMPERATURE_DK, MAX17055_REG_TEMP));
	ret = fuel_gauge_get_prop(fg_dev, FUEL_GAUGE_PRESENT_STATE, &val);
	report_item(fn, user, summary, "API present state matches Status.Bst",
		    ret < 0 ? ret : st_true(val.present_state == present));
	ret = fuel_gauge_get_prop(fg_dev, FUEL_GAUGE_STATUS, &val);
	report_item(fn, user, summary, "API status matches Status register",
		    ret < 0 ? ret : st_eq_u32(val.fg_status, status));
	ret = fuel_gauge_get_prop(fg_dev, FUEL_GAUGE_FLAGS, &val);
	report_item(fn, user, summary, "API flags matches FStat",
		    ret < 0 ? ret : st_eq_u32(val.flags, fstat));
	ret = fuel_gauge_get_prop(fg_dev, FUEL_GAUGE_DESIGN_VOLTAGE_MV, &val);
	report_item(fn, user, summary, "API design voltage matches devicetree",
		    ret < 0 ? ret : st_eq_u32(val.design_volt_mv, FG_DESIGN_MV));
	ret = fuel_gauge_get_prop(fg_dev, (fuel_gauge_prop_t)0xffffU, &val);
	report_item(fn, user, summary, "unknown property rejected with -ENOTSUP",
		    ret == -ENOTSUP ? 0 : -EINVAL);

	if (present) {
		report_item(fn, user, summary, "RepSOC <= 100%",
			    st_true((repsoc >> 8) <= 100U));
		report_item(fn, user, summary, "RepCap <= FullCapRep + 5%",
			    st_true(repcap <= fullcap + fullcap / 20U));
		report_item(fn, user, summary,
			    "FullCapRep within 0.5-2x DesignCap",
			    st_true(designcap > 0U &&
				    fullcap >= designcap / 2U &&
				    fullcap <= designcap * 2U));

		report_item(fn, user, summary, "API relative SOC matches RepSOC",
			    fg_check_live(FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT,
					  MAX17055_REG_REP_SOC));
		report_item(fn, user, summary, "API remaining capacity matches RepCap",
			    fg_check_live(FUEL_GAUGE_REMAINING_CAPACITY_UAH,
					  MAX17055_REG_REP_CAP));
		report_item(fn, user, summary, "API full capacity matches FullCapRep",
			    fg_check_live(FUEL_GAUGE_FULL_CHARGE_CAPACITY_UAH,
					  MAX17055_REG_FULLCAP_REP));
		ret = fuel_gauge_get_prop(fg_dev,
					  FUEL_GAUGE_RUNTIME_TO_EMPTY_MINS, &val);
		if (tte == UINT16_MAX) {
			report_item(fn, user, summary,
				    "API TTE is -ENODATA when 0xffff",
				    ret == -ENODATA ? 0 : -EINVAL);
		} else {
			report_item(fn, user, summary, "API TTE matches register",
				    ret < 0 ? ret :
					      st_eq_u32(val.runtime_to_empty_mins,
							fg_time_mins(tte)));
		}
		ret = fuel_gauge_get_prop(fg_dev,
					  FUEL_GAUGE_RUNTIME_TO_FULL_MINS, &val);
		if (ttf == UINT16_MAX) {
			report_item(fn, user, summary,
				    "API TTF is -ENODATA when 0xffff",
				    ret == -ENODATA ? 0 : -EINVAL);
		} else {
			report_item(fn, user, summary, "API TTF matches register",
				    fg_check_live(FUEL_GAUGE_RUNTIME_TO_FULL_MINS,
						  MAX17055_REG_TTF));
		}
		ret = fuel_gauge_get_prop(fg_dev, FUEL_GAUGE_STATE_OF_HEALTH,
					  &val);
		report_item(fn, user, summary, "API state of health is 1-100%",
			    ret < 0 ? ret :
				      st_range_s64(val.state_of_health, 1, 100));
	} else {
		ret = fuel_gauge_get_prop(fg_dev,
					  FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT,
					  &val);
		report_item(fn, user, summary, "API SOC is -ENODATA when Bst is set",
			    ret == -ENODATA ? 0 : -EINVAL);
		ret = fuel_gauge_get_prop(fg_dev,
					  FUEL_GAUGE_REMAINING_CAPACITY_UAH, &val);
		report_item(fn, user, summary,
			    "API capacity is -ENODATA when Bst is set",
			    ret == -ENODATA ? 0 : -EINVAL);
		ret = fuel_gauge_get_prop(fg_dev,
					  FUEL_GAUGE_RUNTIME_TO_EMPTY_MINS, &val);
		report_item(fn, user, summary, "API TTE is -ENODATA when Bst is set",
			    ret == -ENODATA ? 0 : -EINVAL);
	}

	if (!por) {
		report_item(fn, user, summary, "DesignCap matches devicetree profile",
			    st_eq_u32(designcap, fg_expected_design_raw()));
		report_item(fn, user, summary, "IChgTerm matches devicetree profile",
			    st_eq_u32(ichgterm, fg_expected_ichgterm_raw()));
		report_item(fn, user, summary, "VEmpty matches devicetree profile",
			    st_eq_u32(vempty, fg_expected_vempty_raw()));
		report_item(fn, user, summary,
			    "FullSOCThr matches devicetree profile",
			    st_eq_u32(fullsoc, fg_expected_fullsoc_raw()));
		report_item(fn, user, summary, "ModelCfg model matches devicetree",
			    st_eq_u32((modelcfg & MAX17055_MODELCFG_MODEL_MASK) >>
					      MAX17055_MODELCFG_MODEL_SHIFT,
				      FG_MODEL_ID));
		report_item(fn, user, summary,
			    "Config thermistor path matches devicetree",
			    st_eq_u32((config & MAX17055_CONFIG_TSEL) ? 1U : 0U,
				      FG_EXTERNAL_NTC ? 1U : 0U));
		if (FG_HAS_ALERT_GPIO) {
			report_item(fn, user, summary, "Config BEI/BER enabled",
				    st_true((config & (MAX17055_CONFIG_BEI |
						       MAX17055_CONFIG_BER)) ==
					    (MAX17055_CONFIG_BEI |
					     MAX17055_CONFIG_BER)));
			report_item(fn, user, summary, "Config2 dSOCen enabled",
				    st_true((config2 &
					     MAX17055_CONFIG2_DSOCEN) != 0U));
		}
	} else {
		report_item(fn, user, summary,
			    "POR set: model register checks skipped", -ENOTSUP);
	}

	ret = max17055_get_last_alert(fg_dev, &last_alert);
	report_item(fn, user, summary, "last alert state",
		    ret == -ENODATA ? -ENOTSUP : ret);

	return 0;
#else
	report_item(fn, user, summary, "fuel gauge driver not built", -ENOTSUP);
	return -ENOTSUP;
#endif
}

int reel_quick_pmic(const char **detail)
{
#if REEL_HAS_CHARGER || REEL_HAS_FG
	int failures = 0;

#if REEL_HAS_CHARGER
	{
		struct reel_charger_info info;

		if (reel_charger_get_info(&info) != 0) {
			*detail = "BQ24259 status read failed";
			return -EIO;
		}
	}
#endif
#if REEL_HAS_FG
	{
		struct reel_fg_info info;

		if (reel_fg_get_info(&info) != 0) {
			*detail = "MAX17055 information read failed";
			return -EIO;
		}
		if (info.device_name != 0x4010U) {
			*detail = "MAX17055 DevName mismatch";
			return -EIO;
		}
	}
#endif

	*detail = "charger and fuel gauge identity/status reads OK";
	return failures;
#else
	*detail = "charger and fuel gauge drivers not enabled";
	return -ENOTSUP;
#endif
}
