// kern_memorystatus.h - no jetsam on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#define MEMORYSTATUS_CMD_INCREASE_JETSAM_TASK_LIMIT 22
static inline int memorystatus_control(unsigned int c, int pid, unsigned int f, void *b, unsigned long s) { (void)c; (void)pid; (void)f; (void)b; (void)s; return -1; }
