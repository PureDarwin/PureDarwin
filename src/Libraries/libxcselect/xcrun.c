// xcrun.c - the xcrun and developer tool shim, all of it is in libxcselect
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "xcselect.h"

int main(int argc, char **argv)
{
    xcselect_invoke_xcrun(argv[0], argc - 1, argv + 1, 0);
}
