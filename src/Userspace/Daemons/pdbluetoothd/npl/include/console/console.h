// console.h - NimBLE's console output, to stderr
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_NPL_CONSOLE_H
#define PD_NPL_CONSOLE_H

#include <stdio.h>

#define console_printf(_fmt, ...) fprintf(stderr, _fmt, ##__VA_ARGS__)

#endif
