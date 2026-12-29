// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PureDarwin Project

#include "pd_qwx_compat.h"
#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_radiotap.h>

// the linux helpers qwz.c defines before its headers
#define BITS_PER_LONG		64
#define GENMASK(h, l)	(((~0UL) >> (BITS_PER_LONG - (h) - 1)) & ((~0UL) << (l)))
#define BIT(x)		(1UL << (x))

#include "qwzreg.h"
#include "qwzvar.h"
#include "pd_qwx_glue.h"

extern const struct cfattach qwz_pci_ca;

static struct device *
pd_qwz_alloc(const char *name)
{
	struct device *dev = malloc(qwz_pci_ca.ca_devsize, M_DEVBUF, M_WAITOK | M_ZERO);

	if (dev == NULL)
		return NULL;
	strlcpy(dev->dv_xname, name, sizeof(dev->dv_xname));
	return dev;
}

static void
pd_qwz_free(struct device *dev)
{
	pd80211_purge(dev, qwz_pci_ca.ca_devsize);
	free(dev, M_DEVBUF, qwz_pci_ca.ca_devsize);
}

static int
pd_qwz_match(struct pci_attach_args *pa)
{
	return qwz_pci_ca.ca_match(NULL, NULL, pa);
}

static int
pd_qwz_attach(struct device *dev, struct pci_attach_args *pa)
{
	pd80211_lock();
	qwz_pci_ca.ca_attach(NULL, dev, pa);
	pd80211_unlock();
	// qwz_pci_attach registers its hook only once everything is set up
	return pd80211_hook_set(dev) ? 0 : ENXIO;
}

static int
pd_qwz_attach_hook(struct device *dev)
{
	void (*fn)(struct device *) = pd80211_take_hook(dev);

	if (fn == NULL)
		return ENXIO;
	fn(dev);
	return ((struct qwz_softc *)dev)->attached ? 0 : EIO;
}

static void
pd_qwz_detach(struct device *dev)
{
	pd80211_lock();
	qwz_pci_ca.ca_detach(dev, 0);
	pd80211_unlock();
}

static void
pd_qwz_set_variant(struct device *dev, const char *variant)
{
	struct qwz_softc *sc = (struct qwz_softc *)dev;

	strlcpy(sc->qmi_target.bdf_ext, variant, sizeof(sc->qmi_target.bdf_ext));
}

static struct ieee80211com *
pd_qwz_ic(struct device *dev)
{
	return &((struct qwz_softc *)dev)->sc_ic;
}

const struct pd_qw_ops pd_qwz_ops = {
	"qwz", pd_qwz_alloc, pd_qwz_free, pd_qwz_match, pd_qwz_attach,
	pd_qwz_attach_hook, pd_qwz_detach, pd_qwz_set_variant, pd_qwz_ic,
};
