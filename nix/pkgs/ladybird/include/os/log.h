/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
#ifndef __PD_OS_LOG_WRAPPER_H__
#define __PD_OS_LOG_WRAPPER_H__

#include_next <os/log.h>

#ifndef os_log_type_enabled
static inline bool os_log_type_enabled(os_log_t oslog, os_log_type_t type) {
    (void)oslog;
    (void)type;
    return true;
}
#endif

#endif /* __PD_OS_LOG_WRAPPER_H__ */
