/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_uart.h>
#include <zephyr/sys/atomic.h>

#include "shell_watchdog.h"

static atomic_t command_progress;

void shell_watchdog_progress(void)
{
	atomic_set(&command_progress, 1);
}

bool shell_watchdog_ready(void)
{
	const struct shell *sh = shell_backend_uart_get_ptr();
	static bool probed;
	uint32_t pending;
	bool healthy;

	if (sh == NULL || sh->ctx->tid == NULL) {
		probed = false;
		return false;
	}

	/* Zephyr 4.5 clears RXRDY in shell_signal_handle() before processing
	 * input. Posting it wakes an idle UART shell without injecting bytes.
	 * Only the shell clears the bit. A stuck handler or TXDONE wait leaves
	 * it pending, even when UART interrupts and the workqueue still run.
	 * k_event_post returns the previous bits atomically.
	 */
	pending = k_event_post(&sh->ctx->signal_event, SHELL_SIGNAL_RXRDY);
	healthy = probed && (pending & SHELL_SIGNAL_RXRDY) == 0U;
	probed = true;

	return atomic_clear(&command_progress) != 0 || healthy;
}

#ifdef CONFIG_DRIVER_SHELL_HANG_TEST
static int cmd_shell_hang(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (sh != shell_backend_uart_get_ptr() || k_current_get() != sh->ctx->tid) {
		return -EPERM;
	}

	shell_print(sh, "Blocking the UART shell until watchdog reset");
	for (;;) {
		k_sleep(K_FOREVER);
	}
}

SHELL_CMD_ARG_REGISTER(shell_hang, NULL, "Block the UART shell until watchdog reset",
		       cmd_shell_hang, 1, 0);
#endif
