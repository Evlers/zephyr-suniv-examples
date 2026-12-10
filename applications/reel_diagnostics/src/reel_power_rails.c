/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Evlers Reel diagnostics: reel_power_rails.c.
 */

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/regulator.h>
#include <zephyr/drivers/regulator/ea3056.h>
#include <zephyr/sys/util.h>
#include "reel_backend.h"

#if IS_ENABLED(CONFIG_REGULATOR_EA3056) && DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(ea3056))
static const struct device *const ea3056_outputs[] = {
	DEVICE_DT_GET(DT_NODELABEL(ea3056_dc1)),
	DEVICE_DT_GET(DT_NODELABEL(ea3056_dc2)),
	DEVICE_DT_GET(DT_NODELABEL(ea3056_dc3)),
	DEVICE_DT_GET(DT_NODELABEL(ea3056_ldo)),
};

BUILD_ASSERT(ARRAY_SIZE(ea3056_outputs) == REEL_POWER_RAIL_COUNT);
#endif

int reel_ea3056_get_rails(struct reel_power_rail rails[REEL_POWER_RAIL_COUNT])
{
#if IS_ENABLED(CONFIG_REGULATOR_EA3056) && DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(ea3056))
	if (!rails) {
		return -EINVAL;
	}
	for (unsigned i = 0; i < ARRAY_SIZE(ea3056_outputs); ++i) {
		int32_t voltage_uv;
		int ret;

		if (!device_is_ready(ea3056_outputs[i])) {
			return -ENODEV;
		}
		ret = regulator_get_voltage(ea3056_outputs[i], &voltage_uv);
		if (!ret) {
			ret = ea3056_get_enable_gate(ea3056_outputs[i],
						     &rails[i].enable_requested);
		}
		if (ret) {
			return ret;
		}
		rails[i].nominal_mv = DIV_ROUND_CLOSEST(voltage_uv, 1000);
	}
	return 0;
#else
	ARG_UNUSED(rails);
	return -ENOTSUP;
#endif
}

int reel_ea3056_set_rail(unsigned int index, uint32_t voltage_uv, int32_t *actual_uv)
{
#if IS_ENABLED(CONFIG_REGULATOR_EA3056) && DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(ea3056))
	const struct device *dev;
	int32_t best_uv = 0;
	int32_t best_diff = INT32_MAX;
	unsigned int count;
	int ret;

	if (index >= ARRAY_SIZE(ea3056_outputs) || actual_uv == NULL ||
	    voltage_uv > INT32_MAX) {
		return -EINVAL;
	}

	dev = ea3056_outputs[index];
	if (!device_is_ready(dev)) {
		return -ENODEV;
	}

	count = regulator_count_voltages(dev);
	for (unsigned int i = 0; i < count; ++i) {
		int32_t uv;
		int32_t diff;

		if (regulator_list_voltage(dev, i, &uv) != 0) {
			continue;
		}
		diff = uv - (int32_t)voltage_uv;
		if (diff < 0) {
			diff = -diff;
		}
		if (diff < best_diff) {
			best_diff = diff;
			best_uv = uv;
		}
	}
	if (best_uv == 0) {
		return -ENOTSUP;
	}

	ret = regulator_set_voltage(dev, best_uv, best_uv);
	if (ret == 0) {
		ret = regulator_get_voltage(dev, actual_uv);
	}

	return ret;
#else
	ARG_UNUSED(index);
	ARG_UNUSED(voltage_uv);
	ARG_UNUSED(actual_uv);
	return -ENOTSUP;
#endif
}
