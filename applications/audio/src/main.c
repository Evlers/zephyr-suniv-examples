/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/sys/printk.h>

#include "pcm_output.h"
#include "source.h"

int main(void)
{
	int ret = audio_storage_init();

	if (ret != 0) {
		printk("audio: storage initialization failed (%d)\n", ret);
		return ret;
	}
	if (!pcm_output_ready()) {
		printk("audio: codec is not ready\n");
		return -ENODEV;
	}

	printk("audio: WAV (PCM16) playback from /SD:, /USB: or /DDR:\n");
	printk("Commands: audio play <path> [loop] | stop | status; fs ls /SD: | /USB: | /DDR:\n");
	return 0;
}
