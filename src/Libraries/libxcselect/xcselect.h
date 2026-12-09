// xcselect.h - the developer directory lookup behind xcrun and xcode-select
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PD_XCSELECT_H
#define PD_XCSELECT_H

#include <stdbool.h>
#include <stddef.h>

// the active developer directory, from DEVELOPER_DIR or the xcode_select link, from_env says which
bool xcselect_get_developer_dir_path(char *path, size_t size, bool *from_env, bool *b, bool *c);

// the Developer directory inside an Xcode.app or a command line tools directory
bool xcselect_find_developer_contents_from_path(const char *path, char *out, size_t size, bool *not_xcode);

void *xcselect_get_manpaths(const char *sdk);
unsigned long xcselect_manpaths_get_num_paths(void *manpaths);
const char *xcselect_manpaths_get_path(void *manpaths, unsigned long index);
void xcselect_manpaths_free(void *manpaths);

// there is no installer to ask here, always false
bool xcselect_trigger_install_request(const char *tool);

// argv excludes the program name, name is how the shim was invoked
__attribute__((noreturn)) void xcselect_invoke_xcrun(const char *name, int argc, char *const *argv, int flags);

#endif
