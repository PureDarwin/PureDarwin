// nimble_npl_os_log.h - NimBLE's log levels to stderr, below pd_npl_log_level dropped
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_NIMBLE_NPL_OS_LOG_H
#define PD_NIMBLE_NPL_OS_LOG_H

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

enum { PD_NPL_LOG_DEBUG, PD_NPL_LOG_INFO, PD_NPL_LOG_WARN, PD_NPL_LOG_ERROR, PD_NPL_LOG_CRITICAL };
extern int pd_npl_log_level;
extern bool pd_npl_trace;
void pd_npl_log_write(int level, const char *fmt, va_list args);

#define BLE_NPL_LOG_IMPL(lvl)                                                 \
    static inline void _BLE_NPL_LOG_CAT(                                      \
        BLE_NPL_LOG_MODULE, _BLE_NPL_LOG_CAT(_, lvl))(const char *fmt, ...)   \
    {                                                                         \
        va_list args;                                                         \
        if (PD_NPL_LOG_##lvl < pd_npl_log_level)                              \
            return;                                                           \
        va_start(args, fmt);                                                  \
        pd_npl_log_write(PD_NPL_LOG_##lvl, fmt, args);                         \
        va_end(args);                                                         \
    }

#endif
