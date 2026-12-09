// kdebug_private.h - no kdebug tracing on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define KDBG_CODE(c, s, code) ((((c) & 0xff) << 24) | (((s) & 0xff) << 16) | (((code) & 0x3fff) << 2))
#define DBG_DYLD 31
#define DBG_DYLD_UUID 5
#define DBG_FUNC_START 1
#define DBG_FUNC_END 2
#define DBG_FUNC_NONE 0
static inline bool kdebug_is_enabled(uint32_t code) { (void)code; return false; }
static inline int kdebug_trace(uint32_t code, uint64_t a, uint64_t b, uint64_t c, uint64_t d) { (void)code; (void)a; (void)b; (void)c; (void)d; return 0; }
static inline uint64_t kdebug_trace_string(uint32_t code, uint64_t id, const char *s) { (void)code; (void)id; (void)s; return 0; }
