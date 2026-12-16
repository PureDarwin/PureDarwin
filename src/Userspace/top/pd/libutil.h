/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 * libutil.h for top: PureDarwin ships humanize_number in /usr/lib/libutil.dylib (nix/pkgs/base/libutil-dylib.nix)
 * but no header for it, the flag values match the ones that dylib is built with
 */
#ifndef PD_TOP_LIBUTIL_H
#define PD_TOP_LIBUTIL_H
#include <stddef.h>
#include <stdint.h>

#define HN_DECIMAL 0x01
#define HN_NOSPACE 0x02
#define HN_B 0x04
#define HN_DIVISOR_1000 0x08
#define HN_GETSCALE 0x10
#define HN_AUTOSCALE 0x20

int humanize_number(char *buf, size_t len, int64_t number, const char *suffix, int scale, int flags);
int expand_number(const char *buf, uint64_t *num);

#endif
