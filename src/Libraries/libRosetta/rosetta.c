// rosetta.c - /usr/lib/libRosetta.dylib, the queries about x86_64 code translated to run on arm64
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// PureDarwin runs every process natively for its own architecture, with no translator, so no
// process is ever translated. Xcode links this library and asks while it starts. The translator's
// own calls (the aot_* family) are left out: nothing can call them usefully without one.

#include <stdbool.h>
#include <sys/types.h>

bool rosetta_is_current_process_translated(void);
bool rosetta_is_process_translated(pid_t pid);

bool
rosetta_is_current_process_translated(void)
{
	return false;
}

bool
rosetta_is_process_translated(pid_t pid)
{
	(void)pid;
	return false;
}
