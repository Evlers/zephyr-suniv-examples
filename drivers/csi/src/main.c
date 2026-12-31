/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * suniv CSI single-frame capture and preview example.
 *
 * `csi_capture` prints the negotiated format and a frame summary.  When the
 * board has a suniv RGB display, `csi_preview on` scans captured RGB565
 * frames 1:1 through DEBE LAYER0 and `csi_preview fit` converts and scales
 * packed YUYV with the DE1.0 frontend (DEFE); see csi_preview.c.
 *
 * The CSI node is disabled in the SoC devicetree.  The board overlay
 * boards/mangopi_r3_f1c200s.overlay enables the CSI, the OV5640 module on
 * TWI0 and the 480x272 RGB panel; an OV2640 alternative can be selected with
 * -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_ov2640.overlay.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>

#include "csi_app.h"

K_MUTEX_DEFINE(csi_control);

int main(void)
{
	const struct device *display;

	printk("suniv CSI capture example\n");

	if (!csi_available()) {
		printk("CSI node is disabled. Build for a board with a camera overlay,\n");
		printk("e.g. -b mangopi_r3/f1c200s (boards/mangopi_r3_f1c200s.overlay).\n");
		return 0;
	}

	display = csi_preview_display();
	if (display != NULL && device_is_ready(display)) {
		struct display_capabilities caps;

		display_get_capabilities(display, &caps);
		printk("RGB preview available: csi_preview on (1:1, %ux%u RGB565) "
		       "or csi_preview fit (YUYV + DEFE hardware CSC/scale, "
		       "RGB565 fallback)\n",
		       caps.x_resolution, caps.y_resolution);
	}

	(void)capture_frame(VIDEO_PIX_FMT_RGB565, CSI_DEFAULT_WIDTH, CSI_DEFAULT_HEIGHT);

	return 0;
}
