/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef APP_WATCHDOG_H_
#define APP_WATCHDOG_H_

/**
 * @brief Report application activity to the shared watchdog keeper.
 *
 * Call from a monitored context (LVGL UI tick, main loop). The keeper feeds
 * wdt0 only while pings arrive at least every few seconds; a hung application
 * stops pinging and the watchdog resets the SoC. Driver samples also
 * require progress from the serial shell.
 */
void app_watchdog_ping(void);

/**
 * @brief Ping the keeper forever from the calling thread.
 *
 * Convenience for shell-driven examples whose main() would otherwise return:
 * the thread stays alive as a monitored main loop and pings once per second.
 */
void app_watchdog_run(void);

#endif /* APP_WATCHDOG_H_ */
