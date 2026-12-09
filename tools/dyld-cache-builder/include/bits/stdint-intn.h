// stdint-intn.h - the exact width signed types as Darwin spells them, int64_t is long long
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// dyld-1335 overloads and casts assume Darwin's 64 bit type, the size and calling convention match glibc's
#ifndef _BITS_STDINT_INTN_H
#define _BITS_STDINT_INTN_H 1
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef long long int64_t;
#endif
