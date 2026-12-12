/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP-Hosted-MCU Wi-Fi example for the Evlers Reel (F1C100S).
 *
 * The coprocessor (ESP32-C3 family) runs the esp-hosted-mcu firmware and is
 * attached over SPI1.  The upstream Zephyr drivers provide the transport
 * core and the Wi-Fi netif; the Zephyr Wi-Fi shell provides the `wifi`
 * commands.  This application only brings the interface up and keeps the
 * watchdog fed.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/sys/printk.h>

#include "app_watchdog.h"

int main(void)
{
	const struct device *wifi_dev =
		DEVICE_DT_GET(DT_NODELABEL(esp_hosted_mcu_wifi));
	struct net_if *wifi_iface;
	int ret;

	printk("ESP-Hosted-MCU Wi-Fi example\n");
	printk("Commands: wifi scan | wifi connect -s <ssid> -p <psk> -k 1 | "
	       "wifi status\n");
	printk("DHCP starts after connect; check the lease with net ipv4\n");

	if (!device_is_ready(wifi_dev)) {
		printk("esp-hosted-mcu Wi-Fi device not ready\n");
	} else {
		wifi_iface = net_if_lookup_by_dev(wifi_dev);
		if (wifi_iface == NULL) {
			printk("no network interface for esp-hosted-mcu\n");
		} else {
			ret = net_if_up(wifi_iface);
			if ((ret != 0) && (ret != -EALREADY)) {
				printk("net_if_up failed (%d)\n", ret);
			}
		}
	}

	/* Keep the main loop alive as the monitored watchdog context. */
	app_watchdog_run();

	return 0;
}
