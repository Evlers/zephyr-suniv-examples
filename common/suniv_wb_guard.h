/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Guard lines for the suniv display and VE write-back diagnostics.
 */

#ifndef SUNIV_WB_GUARD_H_
#define SUNIV_WB_GUARD_H_

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/sys/util.h>

#define WB_GUARD_BYTES 32U
#define WB_PAD_BYTES   32U
#define WB_PATTERN     0xa5U

/* span is the entire DMA destination, including rounding and the legal
 * tail burst. The display driver maintains that range, but neither guard.
 */
static inline int wb_guard_prepare(uint8_t *base, size_t span)
{
	uint8_t *tail = base + WB_GUARD_BYTES + span;
	int ret;

	memset(base, WB_PATTERN, span + 2U * WB_GUARD_BYTES);
	if (!IS_ENABLED(CONFIG_DCACHE)) {
		return 0;
	}
	ret = sys_cache_data_flush_range(base, WB_GUARD_BYTES);
	return ret != 0 ? ret : sys_cache_data_flush_range(tail, WB_GUARD_BYTES);
}

static inline int wb_guard_check(uint8_t *base, size_t span)
{
	uint8_t *tail = base + WB_GUARD_BYTES + span;

	if (IS_ENABLED(CONFIG_DCACHE)) {
		int ret = sys_cache_data_invd_range(base, WB_GUARD_BYTES);

		if (ret != 0) {
			return ret;
		}
		ret = sys_cache_data_invd_range(tail, WB_GUARD_BYTES);
		if (ret != 0) {
			return ret;
		}
	}
	for (size_t i = 0; i < WB_GUARD_BYTES; i++) {
		if (base[i] != WB_PATTERN || tail[i] != WB_PATTERN) {
			return -EOVERFLOW;
		}
	}
	return 0;
}

#endif /* SUNIV_WB_GUARD_H_ */
