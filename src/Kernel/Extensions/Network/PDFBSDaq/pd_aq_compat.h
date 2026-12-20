// pd_aq_compat.h - freebsd kpi bits aq uses that the haiku compat layer lacks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_AQ_COMPAT_H
#define PD_AQ_COMPAT_H

// net/rss_config.h, the toeplitz key is 40 bytes
#ifndef RSS_KEYSIZE
#define RSS_KEYSIZE 40
#endif

// sys/syslog.h levels haiku's copy lacks, aq_dbg.h names its trace levels after them
#ifndef LOG_NOTICE
#define LOG_NOTICE 5
#endif
#ifndef LOG_INFO
#define LOG_INFO 6
#endif

// the long atomics on hw->flags, 64 bit on x86_64, the haiku atomics are full barriers
#define atomic_load_acq_long(ptr) ((u_long)atomic_get64((int64 *)(ptr)))
#define atomic_store_rel_long(ptr, val) (void)atomic_set64((int64 *)(ptr), (val))
#define atomic_set_rel_long(ptr, val) (void)atomic_or64((int64 *)(ptr), (val))

// the sized sysctls, haiku's sysctl layer keeps no tree and never runs their handlers
#define CTLTYPE_U32 CTLTYPE_UINT
#define SYSCTL_ADD_U32(ctx, parent, nbr, name, access, ptr, val, descr) \
	SYSCTL_ADD_UINT(ctx, parent, nbr, name, access, ptr, val, descr)
#define SYSCTL_ADD_BOOL(ctx, parent, nbr, name, access, ptr, val, descr) \
	SYSCTL_ADD_UINT(ctx, parent, nbr, name, access, ptr, val, descr)
#define SYSCTL_ADD_COUNTER_U64(ctx, parent, nbr, name, access, ptr, descr) \
	SYSCTL_ADD_UQUAD(ctx, parent, nbr, name, access, ptr, descr)

#endif
