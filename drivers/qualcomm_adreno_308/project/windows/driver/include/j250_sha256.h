/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef J250_SHA256_H
#define J250_SHA256_H
#include <stddef.h>
#include <stdint.h>
int j250_sha256(const void *data, size_t length, uint8_t digest[32]);
#endif
