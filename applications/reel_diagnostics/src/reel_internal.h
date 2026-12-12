/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal interfaces between the diagnostics backend modules.  Not used by
 * the CLI or by UI adapters; they only see reel_backend.h.
 */

#ifndef REEL_INTERNAL_H_
#define REEL_INTERNAL_H_

#include <zephyr/kernel.h>

#include "reel_backend.h"

/*
 * Shared DMA ownership: the audio tone and the DMA copy test both move data
 * with the DMA controller and are serialized to keep their semantics simple.
 */
extern struct k_mutex reel_dma_busy_lock;

/* Capability descriptors. */
void reel_cap_display(struct reel_cap_info *cap);
void reel_cap_backlight(struct reel_cap_info *cap);
void reel_cap_touch(struct reel_cap_info *cap);
void reel_cap_audio(struct reel_cap_info *cap);
void reel_cap_nor(struct reel_cap_info *cap);
void reel_cap_tf(struct reel_cap_info *cap);
void reel_cap_usb_device(struct reel_cap_info *cap);
void reel_cap_usb_host(struct reel_cap_info *cap);
void reel_cap_uart2(struct reel_cap_info *cap);
void reel_cap_twi0(struct reel_cap_info *cap);
void reel_cap_dma(struct reel_cap_info *cap);
void reel_cap_gpio(struct reel_cap_info *cap);
void reel_cap_pmic(struct reel_cap_info *cap);

/*
 * Capability self-tests.  Return 0 on pass, -ENOTSUP/-ENODEV when the test
 * cannot run in this build or hardware state, or another negative errno on a
 * real failure.  On -ENOTSUP/-ENODEV, *detail is set to a static reason.
 */
int reel_quick_display(const char **detail);
int reel_quick_backlight(const char **detail);
int reel_quick_touch(const char **detail);
int reel_quick_audio(const char **detail);
int reel_quick_nor(const char **detail);
int reel_quick_tf(const char **detail);
int reel_quick_usb(const char **detail);
int reel_quick_uart2(const char **detail);
int reel_quick_twi0(const char **detail);
int reel_quick_dma(const char **detail);
int reel_quick_gpio(const char **detail);
int reel_quick_pmic(const char **detail);

/* A single MSC LUN routes to the currently selected physical disk. */
#define REEL_USB_STORAGE_DISK "REEL"

struct reel_usb_storage_info {
	enum reel_usb_storage_medium selected;
	const char *media;
	bool ready;
	bool mounted;
	bool host;
	uint64_t capacity_bytes;
	const char *reason;
};

bool reel_usb_device_enabled(void);
int reel_usb_storage_init(void);
void reel_usb_storage_get_info(struct reel_usb_storage_info *out);
void reel_usb_storage_host_attached(bool attached);

/*
 * Enable or disable the BQ24259 OTG boost that supplies VBUS to the USB
 * Type-C connector.  Used by the USB host build to keep the port powered
 * while the controller is in host mode.
 */
int reel_charger_otg_set(bool enable);
int reel_charger_otg_get(bool *enabled);
int reel_charger_input_present(bool *present);

#endif /* REEL_INTERNAL_H_ */
