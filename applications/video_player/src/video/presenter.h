/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Single in-flight presentation submission and completion fence.
 */

#ifndef VIDEO_PLAYER_PRESENTER_H_
#define VIDEO_PLAYER_PRESENTER_H_

#include <stdbool.h>
#include <stdint.h>

#include "picture.h"

struct display_result {
	int error;
	uint32_t edge;
	int64_t audio_us;
	uint32_t elapsed_us;
};

/**
 * @brief Start one presentation while retaining the decoder lease.
 *
 * @param pic Picture valid through completion and any subsequent scanout.
 * @param parallel Allow a separate worker to present during the next decode.
 *
 * @retval 0 Submission accepted. Collect the result before the next submission.
 * @retval -EBUSY Previous submission has not been collected.
 */
int present_submit(const struct picture *pic, bool parallel);

/**
 * @brief Wait until the display worker has finished accessing the picture.
 *
 * @param[out] result Display result and timing or NULL to discard during teardown.
 *
 * @retval 0 Completion collected. Check the display error before releasing frames.
 * @retval -ENODATA No outstanding presentation.
 * @retval -ETIMEDOUT Keep all leases and retry the fence before closing the stream.
 */
int present_collect(struct display_result *result);

#endif /* VIDEO_PLAYER_PRESENTER_H_ */
