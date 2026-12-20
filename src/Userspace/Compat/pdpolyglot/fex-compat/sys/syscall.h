// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Darwin's own numbers plus the Linux ones FEXCore names. The Linux names get
// numbers no Darwin call uses; pd_linux_syscall is the only consumer.
#pragma once
#include_next <sys/syscall.h>
#define PD_LINUX_SYS_BASE 0x10000
#undef SYS_gettid
#define SYS_futex (PD_LINUX_SYS_BASE + 1)
#define SYS_gettid (PD_LINUX_SYS_BASE + 2)
#define SYS_getcpu (PD_LINUX_SYS_BASE + 3)
#define SYS_tgkill (PD_LINUX_SYS_BASE + 4)
#define SYS_rt_sigprocmask (PD_LINUX_SYS_BASE + 5)
#define SYS_statx (PD_LINUX_SYS_BASE + 6)
#define SYS_renameat2 (PD_LINUX_SYS_BASE + 7)
#define SYS_pidfd_open (PD_LINUX_SYS_BASE + 8)
