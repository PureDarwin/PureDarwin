/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */

/* PureDarwin keeps no wtmpx log yet, so finger finds no past logins and prints "Never logged in" */
#include <stddef.h>
#include <utmpx.h>

void setutxent_wtmp(int dir) { (void)dir; }
void endutxent_wtmp(void) { }
struct utmpx *getutxent_wtmp(void) { return NULL; }
