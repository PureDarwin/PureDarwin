// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// pd_role_root.h - launchd starting an app's bundled XPC service as root, see pd_role_root.c

#ifndef PD_ROLE_ROOT_H
#define PD_ROLE_ROOT_H

#include <sys/types.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>

struct pd_role_target {
	char exe[PATH_MAX];	// the service executable launchd checked
	char tree[PATH_MAX];	// the app folder right under /Applications or /System/Applications
	dev_t dev;
	ino_t ino;
};

// the checks launchd makes when a client asks, why says what refused
bool pd_role_verify(const char *bundle, struct pd_role_target *out, char *why, size_t whylen);

// in the forked child: the app folder walk, the pinned executable, a clean process, then exec; never returns
void pd_role_child_exec(const struct pd_role_target *t, const char *service_name, const char *mach_name,
    void (*fail)(const char *));

#endif
