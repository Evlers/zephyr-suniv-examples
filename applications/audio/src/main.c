/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/media/audio/player.h>
#include <zephyr/sys/printk.h>

#include "media_volume.h"

int main(void)
{
	int ret = media_volume_init();

	if (ret != 0) {
		printk("audio: storage initialization failed (%d)\n", ret);
		return ret;
	}
	ret = audio_player_init(DEVICE_DT_GET(DT_NODELABEL(codec)));
	if (ret != 0) {
		printk("audio: player initialization failed (%d)\n", ret);
		return ret;
	}
	ret = audio_player_set_volume(CONFIG_CODEC_SUNIV_DEFAULT_VOLUME);
	if (ret != 0) {
		printk("audio: default volume failed (%d)\n", ret);
	}
	return ret;
}
