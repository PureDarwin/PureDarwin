// SPDX-License-Identifier: MIT
// qwx(4) as PDQwx.cpp sees it, plain C so the c++ side never includes the openbsd headers
#ifndef PD_QWX_GLUE_H
#define PD_QWX_GLUE_H

#ifdef __cplusplus
extern "C" {
#endif

struct device;
struct ieee80211com;
struct pci_attach_args;

struct device *pd_qwx_alloc(const char *);
void	pd_qwx_free(struct device *);
int	pd_qwx_match(struct pci_attach_args *);
int	pd_qwx_attach(struct device *, struct pci_attach_args *);
int	pd_qwx_attach_hook(struct device *);
void	pd_qwx_detach(struct device *);
void	pd_qwx_set_variant(struct device *, const char *);
struct ieee80211com *pd_qwx_ic(struct device *);
int	pd_qwx_fwcheck(int);

// one table per chip family, PDQwx picks it by pci device id
struct pd_qw_ops {
	const char *name;		/* "qwx" or "qwz", also the firmware dir and the unit prefix */
	struct device *(*alloc)(const char *);
	void	(*free)(struct device *);
	int	(*match)(struct pci_attach_args *);
	int	(*attach)(struct device *, struct pci_attach_args *);
	int	(*attach_hook)(struct device *);
	void	(*detach)(struct device *);
	void	(*set_variant)(struct device *, const char *);
	struct ieee80211com *(*ic)(struct device *);
};
extern const struct pd_qw_ops pd_qwx_ops, pd_qwz_ops;

#ifdef __cplusplus
}
#endif

#endif
