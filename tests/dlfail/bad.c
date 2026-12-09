// bad.c - an image with a flat-namespace data reference nothing defines
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
extern int dep_value(void);
extern void *MISSING_SYM;
void *bad_ref(void) { return &MISSING_SYM; }
int bad_dep(void) { return dep_value(); }
__attribute__((constructor)) static void bad_init(void) { }
