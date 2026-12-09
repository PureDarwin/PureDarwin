// signpost.h - signposts do nothing on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stdint.h>
typedef void *os_log_t;
typedef uint64_t os_signpost_id_t;
#define OS_LOG_DEFAULT ((os_log_t)0)
#define OS_LOG_DISABLED ((os_log_t)0)
#define OS_SIGNPOST_ID_NULL ((os_signpost_id_t)0)
#define OS_SIGNPOST_ID_INVALID ((os_signpost_id_t)~0ull)
#define os_log_create(s, c) ((os_log_t)0)
#define os_signpost_id_generate(l) ((os_signpost_id_t)1)
#define os_signpost_id_make_with_pointer(l, p) ((os_signpost_id_t)(uintptr_t)(p))
#define os_signpost_enabled(l) 0
#define os_signpost_interval_begin(...) do { } while (0)
#define os_signpost_interval_end(...) do { } while (0)
#define os_signpost_event_emit(...) do { } while (0)
#define OS_SIGNPOST_EVENT 0
#define OS_SIGNPOST_INTERVAL_BEGIN 1
#define OS_SIGNPOST_INTERVAL_END 2
#define os_signpost_emit_with_type(...) do { } while (0)
