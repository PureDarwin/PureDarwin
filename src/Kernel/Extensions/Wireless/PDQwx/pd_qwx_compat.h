// SPDX-License-Identifier: MIT
// the openbsd kernel interfaces qwx(4) uses on top of pd80211_compat.h and pd80211_pci.h
#ifndef PD_QWX_COMPAT_H
#define PD_QWX_COMPAT_H

#include "pd80211_pci.h"

#ifdef __cplusplus
extern "C" {
#endif

// fls(9): the 1-based index of the highest set bit, 0 for none. xnu declares fls() in
// osfmk/kern/misc_protos.h but exports no _fls to kexts, and the kernel collection bound
// the import to a panic: qwx_wbm_idle_ring_setup's first call took the X13s down
static inline int
pd_qwx_fls(unsigned int mask)
{
	return mask == 0 ? 0 : 32 - __builtin_clz(mask);
}
#define fls(x)	pd_qwx_fls(x)

// pci ids

#define PCI_VENDOR_QUALCOMM	0x17cb
#define PCI_PRODUCT_QUALCOMM_QCNFA765	0x1103
#define PCI_PRODUCT_QUALCOMM_WCN7850	0x1107

// the rest of the kernel qwx touches

#define IPL_MPSAFE	0
#define PZERO		22
#define RW_WRITE	0x01
#define RW_NOSLEEP	0x02
#define RW_INTR		0x04
#define rw_enter(l, f)	(pd80211_lock(), 0)
#define rw_exit(l)	pd80211_unlock()
#define rw_assert_wrlock(l)	((void)0)

struct refcnt {
	volatile int	r_refs;
};
void	refcnt_init(struct refcnt *);
void	refcnt_take(struct refcnt *);
int	refcnt_rele(struct refcnt *);
void	refcnt_rele_wake(struct refcnt *);
void	refcnt_finalize(struct refcnt *, const char *);

int	loadfirmware(const char *, u_char **, size_t *);

#ifdef __cplusplus
}
#endif

#endif
