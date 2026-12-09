// OSByteOrder.h - the byte swap calls, over the compiler builtins on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_OSBYTEORDER_H
#define PD_HOST_OSBYTEORDER_H
#include <stdint.h>
#define OSSwapInt16(x) __builtin_bswap16(x)
#define OSSwapInt32(x) __builtin_bswap32(x)
#define OSSwapInt64(x) __builtin_bswap64(x)
#define OSSwapBigToHostInt16(x) __builtin_bswap16(x)
#define OSSwapBigToHostInt32(x) __builtin_bswap32(x)
#define OSSwapBigToHostInt64(x) __builtin_bswap64(x)
#define OSSwapHostToBigInt16(x) __builtin_bswap16(x)
#define OSSwapHostToBigInt32(x) __builtin_bswap32(x)
#define OSSwapHostToBigInt64(x) __builtin_bswap64(x)
#define OSSwapLittleToHostInt16(x) ((uint16_t)(x))
#define OSSwapLittleToHostInt32(x) ((uint32_t)(x))
#define OSSwapLittleToHostInt64(x) ((uint64_t)(x))
#define OSSwapHostToLittleInt16(x) ((uint16_t)(x))
#define OSSwapHostToLittleInt32(x) ((uint32_t)(x))
#define OSSwapHostToLittleInt64(x) ((uint64_t)(x))

#include <string.h>
static inline uint16_t OSReadBigInt16(const volatile void *b, uintptr_t o) { uint16_t v; memcpy(&v, (const char *)b + o, 2); return __builtin_bswap16(v); }
static inline uint32_t OSReadBigInt32(const volatile void *b, uintptr_t o) { uint32_t v; memcpy(&v, (const char *)b + o, 4); return __builtin_bswap32(v); }
static inline uint64_t OSReadBigInt64(const volatile void *b, uintptr_t o) { uint64_t v; memcpy(&v, (const char *)b + o, 8); return __builtin_bswap64(v); }
static inline void OSWriteBigInt16(volatile void *b, uintptr_t o, uint16_t v) { v = __builtin_bswap16(v); memcpy((char *)b + o, &v, 2); }
static inline void OSWriteBigInt32(volatile void *b, uintptr_t o, uint32_t v) { v = __builtin_bswap32(v); memcpy((char *)b + o, &v, 4); }
static inline void OSWriteBigInt64(volatile void *b, uintptr_t o, uint64_t v) { v = __builtin_bswap64(v); memcpy((char *)b + o, &v, 8); }
static inline uint16_t OSReadLittleInt16(const volatile void *b, uintptr_t o) { uint16_t v; memcpy(&v, (const char *)b + o, 2); return v; }
static inline uint32_t OSReadLittleInt32(const volatile void *b, uintptr_t o) { uint32_t v; memcpy(&v, (const char *)b + o, 4); return v; }
static inline uint64_t OSReadLittleInt64(const volatile void *b, uintptr_t o) { uint64_t v; memcpy(&v, (const char *)b + o, 8); return v; }
static inline void OSWriteLittleInt16(volatile void *b, uintptr_t o, uint16_t v) { memcpy((char *)b + o, &v, 2); }
static inline void OSWriteLittleInt32(volatile void *b, uintptr_t o, uint32_t v) { memcpy((char *)b + o, &v, 4); }
static inline void OSWriteLittleInt64(volatile void *b, uintptr_t o, uint64_t v) { memcpy((char *)b + o, &v, 8); }
#endif
