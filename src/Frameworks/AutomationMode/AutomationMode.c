// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdbool.h>
#include <stdint.h>

bool XAMIsAutomationModeEnabled(void) {
    return false;
}

void *XAMRegisterAutomationModeChangeHandler(void *queue, void *handler) {
    (void)queue;
    (void)handler;
    return (void *)0;
}
