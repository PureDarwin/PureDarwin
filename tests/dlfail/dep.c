// dep.c - a dependency only the failing images pull in, with an initializer and a terminator
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdio.h>
__attribute__((constructor)) static void dep_init(void) { }
__attribute__((destructor)) static void dep_fini(void) { }
int dep_value(void) { return 7; }
