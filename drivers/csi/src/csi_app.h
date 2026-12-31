/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared declarations for the suniv CSI capture and preview example.
 */

#ifndef CSI_APP_H_
#define CSI_APP_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/video.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/video/video.h>

#define CSI_BUF_ALIGN		32U
#define CSI_DEFAULT_WIDTH	480U
#define CSI_DEFAULT_HEIGHT	272U
#ifdef CONFIG_VIDEO_SUNIV_CSI_TIMEOUT_MS
#define CSI_FRAME_TIMEOUT_MS	(CONFIG_VIDEO_SUNIV_CSI_TIMEOUT_MS + 1000U)
#else
#define CSI_FRAME_TIMEOUT_MS	2000U
#endif

/*
 * Preview needs the suniv display driver, not just any display:
 * suniv_display_present_fb()/present_scaled() hand producer-owned buffers
 * to DEBE LAYER0.
 */
#if DT_HAS_CHOSEN(zephyr_display)
#define CSI_PREVIEW_DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define CSI_HAS_SUNIV_DISPLAY \
	(DT_NODE_HAS_STATUS(CSI_PREVIEW_DISPLAY_NODE, okay) && \
	 DT_NODE_HAS_COMPAT(CSI_PREVIEW_DISPLAY_NODE, allwinner_suniv_display))
#else
#define CSI_HAS_SUNIV_DISPLAY 0
#endif

/* Serialize boot capture and shell changes to the shared camera. */
extern struct k_mutex csi_control;

/**
 * @brief Get the camera controller selected by the board.
 *
 * @return Camera device, or NULL when disabled.
 */
static inline const struct device *csi_video_dev(void)
{
	return DEVICE_DT_GET_OR_NULL(DT_NODELABEL(csi));
}

/**
 * @brief Get the display used for preview.
 *
 * @return Compatible display, or NULL when unavailable.
 */
static inline const struct device *csi_preview_display(void)
{
#if CSI_HAS_SUNIV_DISPLAY
	return DEVICE_DT_GET(CSI_PREVIEW_DISPLAY_NODE);
#else
	return NULL;
#endif
}

/**
 * @brief Check whether the camera controller initialized.
 *
 * @retval true The controller is ready.
 * @retval false The controller is disabled or unavailable.
 */
static inline bool csi_available(void)
{
	const struct device *dev = csi_video_dev();

	return dev != NULL && device_is_ready(dev);
}

/**
 * @brief Negotiate a capture mode while holding csi_control.
 *
 * @param csi Camera controller.
 * @param fmt Requested format, updated on success.
 *
 * @retval 0 The mode is ready for capture.
 * @return Negative format or test pattern control error.
 */
int csi_configure_format(const struct device *csi, struct video_format *fmt);

/**
 * @brief Capture a burst and report the last frame.
 *
 * @param pixelformat Packed video FourCC.
 * @param width Requested width in pixels.
 * @param height Requested height in pixels.
 *
 * @retval 0 Capture and shutdown completed.
 * @retval -EBUSY The camera is in use.
 * @return Other negative capture or device error.
 */
int capture_frame(uint32_t pixelformat, uint32_t width, uint32_t height);

/**
 * @brief Check whether preview owns the camera.
 *
 * @retval true Preview is starting, running or stopping.
 * @retval false Preview is idle.
 */
bool preview_running(void);

/**
 * @brief Start the preview thread while holding csi_control.
 *
 * @param sh Shell receiving the negotiated preview mode.
 * @param fit Enable aspect-preserving scaling.
 *
 * @retval 0 Preview thread created.
 * @retval -EBUSY Preview already active.
 * @return Other negative setup error.
 */
int preview_start(const struct shell *sh, bool fit);

/**
 * @brief Stop preview and join its thread while holding csi_control.
 *
 * @param sh Shell receiving the stop result.
 *
 * @retval 0 Preview stopped or already idle.
 * @return Negative join or shutdown error.
 */
int preview_stop(const struct shell *sh);

/**
 * @brief Print frame rates and error counters.
 *
 * @param sh Shell receiving the statistics.
 */
void preview_print_stats(const struct shell *sh);

#endif /* CSI_APP_H_ */
