// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PureDarwin Project
// the openbsd kernel interfaces bwfm(4) uses on top of pd80211_compat.h and pd80211_pci.h
#ifndef PD_BWFM_COMPAT_H
#define PD_BWFM_COMPAT_H

#include "pd80211_pci.h"

#ifdef __cplusplus
extern "C" {
#endif

// pci ids

#define PCI_VENDOR_BROADCOM	0x14e4
#define PCI_PRODUCT_BROADCOM_BCM4350	0x43a3
#define PCI_PRODUCT_BROADCOM_BCM43602	0x43ba
#define PCI_PRODUCT_BROADCOM_BCM4356	0x43ec
#define PCI_PRODUCT_BROADCOM_BCM4371	0x440d
#define PCI_PRODUCT_BROADCOM_BCM4378	0x4425
#define PCI_PRODUCT_BROADCOM_BCM4387	0x4433

// the rest of the kernel bwfm touches

typedef bus_addr_t	paddr_t;
#define PWAIT		32
#define htolem32(p, v)	(*(uint32_t *)(p) = htole32(v))

#define loadfirmware	pd_bwfm_loadfirmware
int	loadfirmware(const char *, u_char **, size_t *);

#ifdef __cplusplus
}
#endif

#endif
