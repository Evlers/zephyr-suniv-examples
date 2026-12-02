/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared NS2009 helpers for the TWI0 test commands.
 */

#ifndef I2C_TEST_H_
#define I2C_TEST_H_

#include <stdint.h>

#define NS2009_ADDR       0x48U
#define NS2009_CMD_X      0xc0U
#define NS2009_CMD_Y      0xd0U
#define NS2009_CMD_Z1     0xe0U

int ns2009_read(uint8_t command, uint16_t *value);

#endif /* I2C_TEST_H_ */
