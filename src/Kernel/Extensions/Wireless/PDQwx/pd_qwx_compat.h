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

// autoconf

struct device {
	char		dv_xname[16];
};
struct cfattach {
	size_t		ca_devsize;
	int		(*ca_match)(struct device *, void *, void *);
	void		(*ca_attach)(struct device *, struct device *, void *);
	int		(*ca_detach)(struct device *, int);
	int		(*ca_activate)(struct device *, int);
};
struct cfdriver {
	void		**cd_devs;
	const char	*cd_name;
	int		cd_class;
};
#define DV_IFNET	1
#define DVACT_QUIESCE	2
#define DVACT_SUSPEND	3
#define DVACT_RESUME	4
#define DVACT_WAKEUP	5
#define DVACT_POWERDOWN	6
// PDQwx runs the hook itself once the root file system is mounted
void	pd_qwx_mountroot(struct device *, void (*)(struct device *));
void	(*pd_qwx_take_hook(struct device *))(struct device *);
int	pd_qwx_hook_set(struct device *);
#define config_mountroot(dev, fn)	pd_qwx_mountroot((dev), (fn))

// pci ids

#define PCI_VENDOR_QUALCOMM	0x17cb
#define PCI_PRODUCT_QUALCOMM_QCNFA765	0x1103
#define PCI_PRODUCT_QUALCOMM_WCN7850	0x1107

// the rest of the kernel qwx touches

#define le16toh(x)	OSSwapLittleToHostInt16(x)
#define le32toh(x)	OSSwapLittleToHostInt32(x)
#define le64toh(x)	OSSwapLittleToHostInt64(x)

#define IPL_MPSAFE	0
#define PZERO		22
#define RW_WRITE	0x01
#define RW_NOSLEEP	0x02
#define RW_INTR		0x04
#define rw_enter(l, f)	(pd80211_lock(), 0)
#define rw_exit(l)	pd80211_unlock()
#define rw_assert_wrlock(l)	((void)0)
#define taskq_create(n, t, ipl, f)	((struct taskq *)systq)
#define taskq_destroy(tq)	((void)0)

struct refcnt {
	volatile int	r_refs;
};
void	refcnt_init(struct refcnt *);
void	refcnt_take(struct refcnt *);
int	refcnt_rele(struct refcnt *);
void	refcnt_rele_wake(struct refcnt *);
void	refcnt_finalize(struct refcnt *, const char *);

int	loadfirmware(const char *, u_char **, size_t *);
int	pd_qwx_m_defrag(struct mbuf **, int);
#define m_defrag(m, how)	pd_qwx_m_defrag(&(m), (how))
struct ifnet;
int	if_setlladdr(struct ifnet *, const uint8_t *);

#ifdef __cplusplus
}
#endif

#endif
