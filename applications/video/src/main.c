/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/sys/printk.h>

#include "media_volume.h"

int main(void)
{
	int ret = media_volume_init();

	if (ret != 0) {
		printk("video: storage initialization failed (%d)\n", ret);
		return ret;
	}

	printk("MP4 AVC/AAC ready. Run video play /SD:/clip.mp4\n");
	return 0;
}
