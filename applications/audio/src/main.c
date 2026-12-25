/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/sys/printk.h>

#include "media_volume.h"
#include "pcm_output.h"

int main(void)
{
	int ret = media_volume_init();

	if (ret != 0) {
		printk("audio: storage initialization failed (%d)\n", ret);
		return ret;
	}
	if (!pcm_output_ready()) {
		printk("audio: codec is not ready\n");
		return -ENODEV;
	}

	printk("audio: WAV (PCM/float) and MP3 playback from /SD: or /USB:\n");
	printk("Commands: audio play <path> [loop] | stop | status; fs ls /SD: | /USB:\n");
	return 0;
}
