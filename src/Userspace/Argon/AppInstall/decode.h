// decode.h - undo zlib, gzip, bzip2, xz and pbzx streams by their magic
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef DECODE_H
#define DECODE_H

#include <stddef.h>
#include <stdint.h>

// the decoded bytes NUL terminated, anything without a known magic copied as is, caller frees
uint8_t *decodeAll(const uint8_t *in, size_t len, size_t *outLen, size_t hint);

#endif
