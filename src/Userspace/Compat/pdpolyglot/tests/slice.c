// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Says which half of a universal file runs, universal.sh puts the halves together
#include <stdio.h>

#ifndef SLICE
#if defined(__x86_64__)
#define SLICE "x86_64"
#else
#define SLICE "arm64"
#endif
#endif

int main(void)
{
    puts(SLICE);
    return 0;
}
