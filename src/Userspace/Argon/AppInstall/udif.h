// udif.h - read a UDIF disk image (.dmg) into one flat buffer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef UDIF_H
#define UDIF_H

#include <stdint.h>

// the whole image in anonymous memory, a file without a koly trailer is taken as raw
int udifReadFd(int fd, uint8_t **outData, uint64_t *outLen);

#endif
