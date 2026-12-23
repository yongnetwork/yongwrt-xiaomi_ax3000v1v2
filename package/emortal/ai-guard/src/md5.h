/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AI_GUARD_MD5_H
#define AI_GUARD_MD5_H

#include <stddef.h>
#include <stdint.h>

void md5_hex(const uint8_t *data, size_t len, char out_hex[33]);

#endif
