// xwayland_shell.h - xwayland-shell-v1, which wl_surface belongs to which X11 window
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef SWC_XWAYLAND_SHELL_H
#define SWC_XWAYLAND_SHELL_H

struct wl_display;
struct wl_global;

struct wl_global *
xwayland_shell_create(struct wl_display *display);

#endif
