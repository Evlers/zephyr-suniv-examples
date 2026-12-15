/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef SHELL_WATCHDOG_H_
#define SHELL_WATCHDOG_H_

#include <stdbool.h>

#ifdef CONFIG_DRIVER_SHELL_WATCHDOG
/* Called periodically by a single watchdog owner, never by the shell. */
bool shell_watchdog_ready(void);

/* Called only by a long-running shell command after completing a chunk. */
void shell_watchdog_progress(void);
#else
static inline bool shell_watchdog_ready(void)
{
	return true;
}

static inline void shell_watchdog_progress(void)
{
}
#endif

#endif /* SHELL_WATCHDOG_H_ */
