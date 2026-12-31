/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * CSI live preview on the suniv RGB panel.
 *
 * `on` captures the panel's native RGB565 mode straight into two video
 * buffers that the display driver scans out through DEBE LAYER0 (1:1, zero
 * copy).  `fit` captures a sensor mode that fits the panel and lets the
 * DE1.0 frontend (DEFE) convert and scale it: packed YUYV is preferred so
 * the frontend performs the colour-space conversion and scaling in hardware;
 * if the sensor rejects YUYV the example falls back to RGB565, which the
 * display driver expands to XRGB8888 before scaling.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/display/suniv_display.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "csi_app.h"

#define PREVIEW_JOIN_TIMEOUT_MS	(CSI_FRAME_TIMEOUT_MS + 2000U)
#define PREVIEW_THREAD_PRIO	K_PRIO_PREEMPT(7)
#define PREVIEW_STACK_SIZE	3072U

enum preview_path {
	PREVIEW_PATH_DIRECT = 0,	/* zero-copy DEBE LAYER0 scanout */
	PREVIEW_PATH_DEFE,		/* DEFE scaling into DEBE LAYER0 */
	PREVIEW_PATH_DEFE_FALLBACK,	/* DEFE refused; 1:1 attempted */
};

static struct video_format preview_fmt;
static struct video_buffer *preview_buf[2];
static int preview_result;
static atomic_t preview_run;
static atomic_t preview_active;
static atomic_t preview_frames;
static atomic_t preview_drops;
static atomic_t preview_errors;
static int64_t preview_started_ms;
static int64_t preview_elapsed_ms;
static bool preview_buffers_allocated;
static bool preview_thread_started;
static size_t preview_buffer_bytes;
static enum preview_path preview_path;
static uint16_t preview_panel_w;
static uint16_t preview_panel_h;
static uint16_t preview_dst_x;
static uint16_t preview_dst_y;
static uint16_t preview_dst_w;
static uint16_t preview_dst_h;
static struct k_thread preview_thread;
K_THREAD_STACK_DEFINE(preview_stack, PREVIEW_STACK_SIZE);

bool preview_running(void)
{
	return atomic_get(&preview_active) != 0;
}

#if CSI_HAS_SUNIV_DISPLAY
/* DEFE temporarily replaces layer 0. Detaching restores its old SDRAM
 * address, so it must not point at a buffer that will contain YUYV.
 */
static int preview_prepare_display(const struct device *display, bool scaled)
{
	int ret = suniv_display_scaled_stop(display);

	if (ret || !scaled) {
		return ret;
	}
	const void *front = suniv_display_last_presented(display);

	if (front != preview_buf[0]->buffer && front != preview_buf[1]->buffer) {
		return 0;
	}
	void *fb = display_get_framebuffer(display);

	if (!fb) {
		return -ENOTSUP;
	}
	ret = suniv_display_present_fb(display, fb, NULL);
	return ret ? ret : suniv_display_wait_presented(display);
}

static bool preview_source_is_panel(void)
{
	return preview_fmt.width == preview_panel_w &&
	       preview_fmt.height == preview_panel_h;
}

static int preview_present(const struct video_buffer *vbuf)
{
	const struct device *display = csi_preview_display();
	int ret;

	if (preview_path == PREVIEW_PATH_DEFE) {
		struct suniv_display_frame frame = {
			.fmt = preview_fmt.pixelformat == VIDEO_PIX_FMT_YUYV ?
				       SUNIV_DISPLAY_FMT_YUYV :
				       SUNIV_DISPLAY_FMT_RGB565,
			.data = { vbuf->buffer },
			.stride = { preview_fmt.pitch },
			.width = preview_fmt.width,
			.height = preview_fmt.height,
			/* OV5640 DVP YUV output is BT.601 studio range. */
			.color_range = SUNIV_DISPLAY_RANGE_LIMITED,
		};

		/* The frontend stream keeps reading vbuf until the next
		 * present_scaled() call or suniv_display_scaled_stop(). */
		ret = suniv_display_present_scaled(display, 0, &frame,
						   preview_dst_x, preview_dst_y,
						   preview_dst_w, preview_dst_h);
		if (ret == -ENOTSUP) {
			/* DEBE cannot scan YUYV directly, so a frontend-less build
			 * has no valid 1:1 fallback for this format. */
			if (preview_fmt.pixelformat != VIDEO_PIX_FMT_RGB565) {
				printk("preview: DEFE rejected YUYV (%d); DEBE "
				       "cannot scan YUYV 1:1, stopping\n", ret);
				return ret;
			}
			preview_path = PREVIEW_PATH_DEFE_FALLBACK;
			if (preview_source_is_panel()) {
				printk("preview: DEFE unavailable (%d); "
				       "falling back to 1:1 scanout\n", ret);
			} else {
				printk("preview: DEFE unavailable (%d) and a %ux%u "
				       "source cannot be scanned 1:1 on a %ux%u "
				       "panel\n", ret, preview_fmt.width,
				       preview_fmt.height, preview_panel_w,
				       preview_panel_h);
				return ret;
			}
		} else if (ret == -ENOMEM) {
			printk("preview: DEFE staging buffer allocation failed; "
			       "increase CONFIG_HEAP_MEM_POOL_SIZE\n");
			return ret;
		} else {
			/* present_scaled() waited for the VSYNC load, so the
			 * previous buffer is free again. */
			return ret;
		}
	}

	/*
	 * 1:1 zero-copy scanout: present_fb() programs the DEBE address
	 * asynchronously, so wait for the latch before the previous buffer is
	 * reused as the next capture target.
	 */
	ret = suniv_display_present_fb(display, vbuf->buffer, NULL);
	if (ret != 0) {
		return ret;
	}

	return suniv_display_wait_presented(display);
}
#else
static int preview_present(const struct video_buffer *vbuf)
{
	ARG_UNUSED(vbuf);
	return -ENOTSUP;
}
#endif

static int preview_alloc_buffers(size_t frame_size)
{
	if (preview_buffers_allocated) {
		/* Buffers are kept for the lifetime of the process because
		 * DEBE may still scan one; a larger frame than the current
		 * allocation cannot be served safely. */
		if (frame_size > preview_buffer_bytes) {
			printk("preview: %u-byte buffers are too small for the "
			       "%u-byte frame; reboot before changing preview "
			       "mode\n", (uint32_t)preview_buffer_bytes,
			       (uint32_t)frame_size);
			return -ENOMEM;
		}
		return 0;
	}

	for (size_t i = 0U; i < ARRAY_SIZE(preview_buf); i++) {
		preview_buf[i] = video_buffer_aligned_alloc(frame_size,
							    CSI_BUF_ALIGN, K_NO_WAIT);
		if (preview_buf[i] == NULL) {
			for (size_t j = 0U; j < i; j++) {
				(void)video_buffer_release(preview_buf[j]);
				preview_buf[j] = NULL;
			}
			printk("no video buffer %u (%u bytes); the pool allows "
			       "CONFIG_VIDEO_BUFFER_POOL_NUM_MAX buffer\n",
			       (uint32_t)i, (uint32_t)frame_size);
			return -ENOMEM;
		}
	}

	preview_buffer_bytes = frame_size;
	preview_buffers_allocated = true;
	return 0;
}

static int preview_capture_start(struct video_buffer *vbuf)
{
	const struct device *csi = csi_video_dev();
	int ret;

	vbuf->type = VIDEO_BUF_TYPE_OUTPUT;
	ret = video_enqueue(csi, vbuf);
	if (ret < 0) {
		printk("preview: enqueue failed (%d)\n", ret);
		return ret;
	}

	ret = video_stream_start(csi, VIDEO_BUF_TYPE_OUTPUT);
	if (ret < 0) {
		printk("preview: capture start failed (%d)\n", ret);
	}

	return ret;
}

/*
 * Two-buffer rotation: capture into one buffer while DEBE scans the other.
 * After a frame-done event the filled buffer is presented at VSYNC; once
 * that load completes, the buffer that was scanned before becomes free and
 * is the next capture target.  A buffer is therefore never written while it
 * is being scanned.  Capture is idle during the VSYNC wait, so the preview
 * rate is one frame per (capture time + up to one VSYNC).
 */
static void preview_thread_fn(void *p1, void *p2, void *p3)
{
	const struct device *csi = csi_video_dev();
	struct video_buffer *vbuf;
	struct video_buffer *next;
	struct video_buffer *first;
	int ret;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	/* If the previous session left one buffer on screen, start capture in
	 * the other one; it is the only buffer DEBE is not scanning. */
	first = preview_buf[0];
#if CSI_HAS_SUNIV_DISPLAY
	if (suniv_display_last_presented(csi_preview_display()) == first->buffer) {
		first = preview_buf[1];
	}
#endif
	ret = preview_capture_start(first);
	if (ret < 0) {
		goto out;
	}

	while (atomic_get(&preview_run) != 0) {
		ret = video_dequeue(csi, &vbuf, K_MSEC(CSI_FRAME_TIMEOUT_MS));
		if (ret < 0) {
			printk("preview: no frame within %u ms (%d)\n",
			       CSI_FRAME_TIMEOUT_MS, ret);
			break;
		}

		if (vbuf->bytesused != preview_fmt.size) {
			atomic_inc(&preview_drops);
			printk("preview: capture aborted (FIFO overrun or timeout)\n");
			if (atomic_get(&preview_run) == 0) {
				break;
			}
			ret = preview_capture_start(vbuf);
			if (ret < 0) {
				break;
			}
			continue;
		}

		ret = preview_present(vbuf);
		if (ret) {
			/* A failed fence never frees the previous scan buffer. */
			break;
		}
		atomic_inc(&preview_frames);

		if (atomic_get(&preview_run) == 0) {
			break;
		}

		next = (vbuf == preview_buf[0]) ? preview_buf[1] : preview_buf[0];
		ret = preview_capture_start(next);
		if (ret < 0) {
			break;
		}
	}

out:
	preview_result = video_stream_stop(csi, VIDEO_BUF_TYPE_OUTPUT);
	while (video_dequeue(csi, &vbuf, K_NO_WAIT) == 0) {
	}
#if CSI_HAS_SUNIV_DISPLAY
	if (preview_path == PREVIEW_PATH_DEFE) {
		int stop = suniv_display_scaled_stop(csi_preview_display());

		if (!preview_result) {
			preview_result = stop;
		}
	}
#endif
	if (!preview_result) {
		preview_result = ret;
	}
	if (preview_result) {
		atomic_inc(&preview_errors);
		printk("preview failed (%d)\n", preview_result);
	}
	preview_elapsed_ms = k_uptime_get() - preview_started_ms;
	atomic_set(&preview_run, 0);
	atomic_set(&preview_active, 0);
	printk("preview thread stopped: frames=%ld drops=%ld errors=%ld\n",
	       atomic_get(&preview_frames), atomic_get(&preview_drops),
	       atomic_get(&preview_errors));
}

/*
 * Aspect-preserving placement ("fit"): scale the source into the panel and
 * centre it, leaving the remaining edges to the DEBE background colour.
 */
static void preview_fit_rect(uint16_t src_w, uint16_t src_h,
			     uint16_t panel_w, uint16_t panel_h,
			     uint16_t *dx, uint16_t *dy,
			     uint16_t *dw, uint16_t *dh)
{
	uint32_t w;
	uint32_t h;

	if ((uint32_t)src_w * panel_h >= (uint32_t)panel_w * src_h) {
		/* Source is wider than the panel: fill the width. */
		w = panel_w;
		h = (uint32_t)panel_w * src_h / src_w;
	} else {
		h = panel_h;
		w = (uint32_t)panel_h * src_w / src_h;
	}

	*dw = (uint16_t)MAX(w, 1U);
	*dh = (uint16_t)MAX(h, 1U);
	*dx = (uint16_t)((panel_w - *dw) / 2U);
	*dy = (uint16_t)((panel_h - *dh) / 2U);
}

static int preview_negotiate_fit(struct video_format *fmt,
				 uint16_t panel_w, uint16_t panel_h)
{
	const struct device *csi = csi_video_dev();
	/* Prefer packed YUYV: the DE1.0 frontend converts and scales it in
	 * hardware.  RGB565 stays as the fallback for sensors without a DVP
	 * YUYV mode; the display driver then expands it to XRGB8888 on the
	 * CPU before scaling. */
	static const uint32_t formats[] = {
		VIDEO_PIX_FMT_YUYV,
		VIDEO_PIX_FMT_RGB565,
	};
	/* OV5640 DVP modes; the panel mode is tried first so a panel that
	 * matches a sensor mode keeps the 1:1 path for RGB565.  The largest
	 * mode that fits the panel wins. */
	static const struct {
		uint16_t w;
		uint16_t h;
	} modes[] = {
		{CSI_DEFAULT_WIDTH, CSI_DEFAULT_HEIGHT},
		{320, 240},
		{160, 120},
	};
	struct video_format try;
	int ret = -ENOTSUP;

	for (size_t f = 0U; f < ARRAY_SIZE(formats); f++) {
		fmt->pixelformat = formats[f];
		fmt->width = panel_w;
		fmt->height = panel_h;
		ret = csi_configure_format(csi, fmt);
		if (ret != -ENOTSUP) {
			return ret;
		}

		for (size_t i = 0U; i < ARRAY_SIZE(modes); i++) {
			if (modes[i].w == panel_w && modes[i].h == panel_h) {
				continue;
			}
			try = *fmt;
			try.width = modes[i].w;
			try.height = modes[i].h;
			ret = csi_configure_format(csi, &try);
			if (ret == 0) {
				*fmt = try;
				return 0;
			}
			if (ret != -ENOTSUP) {
				return ret;
			}
		}

		if (formats[f] == VIDEO_PIX_FMT_YUYV) {
			printk("preview fit: sensor rejected YUYV; falling back "
			       "to RGB565\n");
		}
	}

	return ret;
}

int preview_start(const struct shell *sh, bool fit)
{
	const struct device *csi = csi_video_dev();
	const struct device *display = csi_preview_display();
	struct display_capabilities caps;
	struct video_format fmt = {
		.type = VIDEO_BUF_TYPE_OUTPUT,
		.pixelformat = VIDEO_PIX_FMT_RGB565,
	};
	size_t frame_size;
	size_t panel_bytes;
	uint16_t panel_w;
	uint16_t panel_h;
	int ret;

	if (!csi_available()) {
		shell_error(sh, "CSI is not enabled; build with a camera board overlay");
		return -ENODEV;
	}

	if (display == NULL) {
		shell_error(sh, "no allwinner,suniv-display in chosen zephyr,display");
		return -ENODEV;
	}

	if (!device_is_ready(display)) {
		shell_error(sh, "display %s is not ready", display->name);
		return -ENODEV;
	}

	if (atomic_cas(&preview_active, 0, 1) == false) {
		shell_error(sh, "preview is already running");
		return -EBUSY;
	}

	/* A previous session may have ended on its own (capture or display
	 * error) without csi_preview off; reap that thread before reusing the
	 * k_thread object and stack. */
	if (preview_thread_started) {
		ret = k_thread_join(&preview_thread, K_MSEC(PREVIEW_JOIN_TIMEOUT_MS));
		if (ret != 0) {
			shell_error(sh, "previous preview thread is still running (%d)", ret);
			atomic_set(&preview_active, 0);
			return ret;
		}
		preview_thread_started = false;
	}

	display_get_capabilities(display, &caps);
	if (caps.current_pixel_format != PIXEL_FORMAT_RGB_565 ||
	    (caps.supported_pixel_formats & PIXEL_FORMAT_RGB_565) == 0U) {
		shell_error(sh, "display does not provide RGB565 scanout");
		ret = -ENOTSUP;
		goto fail;
	}

	panel_w = caps.x_resolution;
	panel_h = caps.y_resolution;

	if (fit) {
		ret = preview_negotiate_fit(&fmt, panel_w, panel_h);
		if (ret < 0) {
			shell_error(sh, "CSI/sensor has no mode for the %ux%u panel "
				    "(%d); check the sensor probe and its DVP mode list",
				    panel_w, panel_h, ret);
			goto fail;
		}
	} else {
		fmt.width = panel_w;
		fmt.height = panel_h;
		ret = csi_configure_format(csi, &fmt);
		if (ret < 0) {
			shell_error(sh, "CSI/sensor rejected %ux%u RGB565 (%d); "
				    "check the sensor probe and its DVP mode list",
				    fmt.width, fmt.height, ret);
			goto fail;
		}

		if (fmt.width != panel_w || fmt.height != panel_h ||
		    fmt.pitch != panel_w * 2U) {
			shell_error(sh, "negotiated %ux%u pitch %u does not match "
				    "panel %ux%u", fmt.width, fmt.height, fmt.pitch,
				    panel_w, panel_h);
			ret = -ENOTSUP;
			goto fail;
		}
	}

	preview_panel_w = panel_w;
	preview_panel_h = panel_h;
	preview_dst_x = 0U;
	preview_dst_y = 0U;
	preview_dst_w = panel_w;
	preview_dst_h = panel_h;
	if (fit) {
		preview_fit_rect(fmt.width, fmt.height, panel_w, panel_h,
				 &preview_dst_x, &preview_dst_y,
				 &preview_dst_w, &preview_dst_h);
	}

	/* The 1:1 path needs a panel-sized buffer; hold at least that much so
	 * switching between `on` and `fit` never needs a reallocation while
	 * DEBE may still scan one buffer. */
	panel_bytes = (size_t)panel_w * panel_h * 2U;
	frame_size = MAX(ROUND_UP(fmt.size, CSI_BUF_ALIGN), panel_bytes);
	ret = preview_alloc_buffers(frame_size);
	if (ret < 0) {
		shell_error(sh, "cannot allocate two %u-byte capture buffers",
			    (uint32_t)frame_size);
		goto fail;
	}

	ret = display_blanking_off(display);
	if (ret < 0) {
		shell_error(sh, "display_blanking_off failed (%d)", ret);
		goto fail;
	}

	/* DEBE scans RGB565 only, so YUYV always goes through DEFE even when
	 * the source already matches the panel size (the frontend then only
	 * performs colour-space conversion). */
	if (!fit || (fmt.pixelformat == VIDEO_PIX_FMT_RGB565 &&
		     fmt.width == panel_w && fmt.height == panel_h)) {
		preview_path = PREVIEW_PATH_DIRECT;
	} else {
		preview_path = PREVIEW_PATH_DEFE;
	}

#if CSI_HAS_SUNIV_DISPLAY
	ret = preview_prepare_display(display, preview_path == PREVIEW_PATH_DEFE);
	if (ret) {
		shell_error(sh, "cannot release previous scanout (%d)", ret);
		goto fail;
	}
#endif
	preview_result = 0;
	preview_fmt = fmt;
	preview_elapsed_ms = 0;
	atomic_set(&preview_frames, 0);
	atomic_set(&preview_drops, 0);
	atomic_set(&preview_errors, 0);
	atomic_set(&preview_run, 1);
	preview_started_ms = k_uptime_get();

	k_thread_create(&preview_thread, preview_stack,
			K_THREAD_STACK_SIZEOF(preview_stack), preview_thread_fn,
			NULL, NULL, NULL, PREVIEW_THREAD_PRIO, 0, K_NO_WAIT);
	preview_thread_started = true;

	if (preview_path == PREVIEW_PATH_DIRECT) {
		shell_print(sh, "preview %s: %ux%u %s, pitch %u, %u bytes/frame, "
			    "two capture buffers (1:1 zero-copy DEBE LAYER0 scanout)",
			    fit ? "fit" : "on", fmt.width, fmt.height,
			    VIDEO_FOURCC_TO_STR(fmt.pixelformat), fmt.pitch,
			    (uint32_t)frame_size);
		if (fit) {
			shell_print(sh, "source already matches the %ux%u panel; "
				    "DEFE stays off", panel_w, panel_h);
		}
	} else if (fmt.pixelformat == VIDEO_PIX_FMT_YUYV) {
		shell_print(sh, "preview fit: %ux%u YUYV, pitch %u -> %ux%u at "
			    "(%u,%u) on %ux%u panel (DEFE hardware CSC + scale; "
			    "no CPU format expansion, DEBE LAYER0 video channel)",
			    fmt.width, fmt.height, fmt.pitch,
			    preview_dst_w, preview_dst_h,
			    preview_dst_x, preview_dst_y, panel_w, panel_h);
	} else {
		shell_print(sh, "preview fit: %ux%u RGB565, pitch %u -> %ux%u at "
			    "(%u,%u) on %ux%u panel (DEFE scales; RGB565 expanded "
			    "to XRGB8888, DEBE LAYER0 video channel)",
			    fmt.width, fmt.height, fmt.pitch,
			    preview_dst_w, preview_dst_h,
			    preview_dst_x, preview_dst_y, panel_w, panel_h);
	}
	return 0;

fail:
	atomic_set(&preview_active, 0);
	return ret;
}

int preview_stop(const struct shell *sh)
{
	int ret;

	if (!preview_thread_started) {
		shell_print(sh, "preview is not running");
		return 0;
	}

	atomic_set(&preview_run, 0);
	ret = k_thread_join(&preview_thread, K_MSEC(PREVIEW_JOIN_TIMEOUT_MS));
	if (ret != 0) {
		shell_error(sh, "preview thread did not stop within %u ms (%d)",
			    PREVIEW_JOIN_TIMEOUT_MS, ret);
		return ret;
	}

	preview_thread_started = false;
	if (preview_result) {
		shell_error(sh, "preview failed (%d)", preview_result);
		return preview_result;
	}
	shell_print(sh, "preview stopped");
	return 0;
}

void preview_print_stats(const struct shell *sh)
{
	int64_t elapsed_ms;
	uint64_t fps_x100 = 0U;
	uint32_t frames = (uint32_t)atomic_get(&preview_frames);
	uint32_t drops = (uint32_t)atomic_get(&preview_drops);
	uint32_t errors = (uint32_t)atomic_get(&preview_errors);

	if (preview_fmt.width == 0U) {
		shell_print(sh, "preview has never run");
		return;
	}

	if (preview_running()) {
		elapsed_ms = k_uptime_get() - preview_started_ms;
	} else {
		elapsed_ms = preview_elapsed_ms;
	}

	if (elapsed_ms > 0) {
		fps_x100 = ((uint64_t)frames * 100000U) / (uint64_t)elapsed_ms;
	}

	shell_print(sh, "preview: %s %ux%u %s %s frames=%u drops=%u errors=%u "
		    "elapsed=%lld ms fps=%llu.%02llu",
		    preview_running() ? "on" : "off", preview_fmt.width,
		    preview_fmt.height,
		    VIDEO_FOURCC_TO_STR(preview_fmt.pixelformat),
		    preview_path == PREVIEW_PATH_DEFE ? "DEFE" :
		    preview_path == PREVIEW_PATH_DEFE_FALLBACK ? "1:1-fallback" :
		    "1:1",
		    frames, drops, errors,
		    (long long)elapsed_ms,
		    (unsigned long long)(fps_x100 / 100U),
		    (unsigned long long)(fps_x100 % 100U));

#if CSI_HAS_SUNIV_DISPLAY
	struct suniv_display_stats dstats;

	if (suniv_display_get_stats(csi_preview_display(), &dstats) == 0) {
		shell_print(sh, "display: frames=%u swaps=%u vsync=%u "
			    "vsync_timeouts=%u debe_load_timeouts=%u drops=%u "
			    "fe_frames=%u conversions=%u fe_errors=%u blanked=%d",
			    dstats.frame_count, dstats.swap_count,
			    dstats.vsync_count, dstats.vsync_timeouts,
			    dstats.debe_load_timeouts, dstats.frame_drops,
			    dstats.fe_frames, dstats.fe_conversions,
			    dstats.fe_errors, dstats.blanked);
	}
#endif
}
