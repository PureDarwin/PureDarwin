// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef VIRGL_PUREDARWIN_PUBLIC_H
#define VIRGL_PUREDARWIN_PUBLIC_H

struct virgl_winsys;
struct sw_winsys;

struct virgl_winsys *virgl_puredarwin_winsys_wrap(struct sw_winsys *sws);

#endif /* VIRGL_PUREDARWIN_PUBLIC_H */
