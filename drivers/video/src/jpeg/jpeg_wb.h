/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * DEFE JPEG write-back test command.
 */

#ifndef JPEG_WB_H_
#define JPEG_WB_H_

#include <stddef.h>

#include <zephyr/shell/shell.h>

/**
 * @brief Decode an embedded test image and check DEFE write-back output.
 *
 * @param sh Shell instance for output.
 * @param argc Argument count.
 * @param argv Arguments: <index> [dst_w dst_h].
 *
 * @retval 0 Decode, write-back and colour checks succeeded.
 * @retval -EINVAL Invalid arguments or destination size.
 * @retval -ENODEV VE or display is not ready.
 * @retval -EBUSY Player output buffer is active.
 * @retval -EILSEQ Colour bar verification failed.
 * @return Other negative errors from decode or display operations.
 */
int jpeg_cmd_wb(const struct shell *sh, size_t argc, char **argv);

#endif /* JPEG_WB_H_ */
