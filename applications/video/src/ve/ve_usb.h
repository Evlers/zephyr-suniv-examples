/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * USB host and OTG boost support for the video application.
 */

#ifndef VE_USB_H_
#define VE_USB_H_

#include <zephyr/shell/shell.h>

/**
 * @brief Initialize the optional USB host stack and OTG boost.
 *
 * Records the result of usbh_init()/usbh_enable() for ve_usb_status().
 */
void ve_usb_init(void);

/**
 * @brief Print USB controller, host stack and MSC status.
 *
 * @param sh Shell instance for output.
 *
 * @retval 0 Status printed.
 * @retval -ENOTSUP USB host or MSC support is not built in.
 * @return Negative error from usbh_msc_get_info() when the query fails.
 */
int ve_usb_status(const struct shell *sh);

#endif /* VE_USB_H_ */
