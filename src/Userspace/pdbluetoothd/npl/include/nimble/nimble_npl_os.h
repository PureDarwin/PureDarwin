// nimble_npl_os.h - NimBLE porting layer on Darwin
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_NIMBLE_NPL_OS_H
#define PD_NIMBLE_NPL_OS_H

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "os_types.h"
#include "nimble/nimble_npl_atomic_builtin.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_NPL_OS_ALIGNMENT 8
#define BLE_NPL_TIME_FOREVER UINT32_MAX

struct ble_npl_eventq *ble_npl_eventq_dflt_get(void);
void ble_npl_eventq_run(struct ble_npl_eventq *evq);

#define BLE_NPL_MUTEX_LOCKED_BY_CUR_TASK 1
int ble_npl_mutex_locked_by_cur_task(struct ble_npl_mutex *mu);

#ifdef __cplusplus
}
#endif

#endif
