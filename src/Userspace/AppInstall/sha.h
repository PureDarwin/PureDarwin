// sha.h - SHA-1 and SHA-256 for checking xar archives
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef SHA_H
#define SHA_H

#include <stddef.h>
#include <stdint.h>

struct sha {
    int bits;            // 1 for SHA-1, 256 for SHA-256
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    size_t fill;
};

void shaInit(struct sha *s, int bits);
void shaUpdate(struct sha *s, const void *p, size_t n);
// writes 20 or 32 bytes, returns the count
size_t shaFinal(struct sha *s, uint8_t *out);

#endif
