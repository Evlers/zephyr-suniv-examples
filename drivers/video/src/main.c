/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * suniv video application entry point.
 */

#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "media_volume.h"
#include "mjpeg_player.h"
#include "ve_usb.h"

int main(void)
{
	int ret = mjpeg_player_init();

	if (ret != 0 && ret != -EALREADY) {
		printk("MJPEG worker init failed: %d\n", ret);
	}
	ve_usb_init();
	(void)media_volume_init();

	printk("Suniv VE video player\n");
	printk("Commands: ve info | ve reset | ve usb | ve_jpeg list | "
	       "ve_jpeg decode <index> [layer N] | ve_jpeg wb <index>\n");
	printk("          ve_mjpeg list | play <stream> | file <path> | "
	       "stop | status\n");

#if defined(CONFIG_VIDEO_MP4_PLAYER)
	printk("          ve_mp4 play|bench|wb|check <path> [ms] | status | pause | resume | seek <ms> | stop\n");
#endif
	return 0;
}
