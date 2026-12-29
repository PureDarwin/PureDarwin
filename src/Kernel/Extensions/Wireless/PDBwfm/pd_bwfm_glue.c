// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PureDarwin Project
// what PDBwfm.cpp needs from bwfm(4) without seeing its softc: attach and detach

#include "pd_bwfm_compat.h"
#include <net80211/ieee80211_var.h>

#include "bwfmvar.h"
#include "pd_bwfm_glue.h"

extern const struct cfattach bwfm_pci_ca;

struct device *
pd_bwfm_alloc(const char *name)
{
	struct device *dev = malloc(bwfm_pci_ca.ca_devsize, M_DEVBUF, M_WAITOK | M_ZERO);

	if (dev == NULL)
		return NULL;
	strlcpy(dev->dv_xname, name, sizeof(dev->dv_xname));
	return dev;
}

void
pd_bwfm_free(struct device *dev)
{
	// timeouts and tasks still queued in the softc must not run after this
	pd80211_purge(dev, bwfm_pci_ca.ca_devsize);
	free(dev, M_DEVBUF, bwfm_pci_ca.ca_devsize);
}

int
pd_bwfm_match(struct pci_attach_args *pa)
{
	return bwfm_pci_ca.ca_match(NULL, NULL, pa);
}

// the bars and the interrupt, no firmware yet
int
pd_bwfm_attach(struct device *dev, struct pci_attach_args *pa)
{
	pd80211_lock();
	bwfm_pci_ca.ca_attach(NULL, dev, pa);
	pd80211_unlock();

	// bwfm_pci_attach registers its hook only once everything is set up
	return pd80211_hook_set(dev) ? 0 : ENXIO;
}

// the firmware half, run once the root file system is there
int
pd_bwfm_attach_hook(struct device *dev)
{
	void (*fn)(struct device *) = pd80211_take_hook(dev);

	if (fn == NULL)
		return ENXIO;
	// bwfm sleeps on the firmware's answers, and tsleep_nsec wants the lock held
	pd80211_lock();
	fn(dev);
	pd80211_unlock();
	return ((struct bwfm_softc *)dev)->sc_initialized ? 0 : EIO;
}

void
pd_bwfm_detach(struct device *dev)
{
	pd80211_lock();
	bwfm_pci_ca.ca_detach(dev, 0);
	pd80211_unlock();
}

struct ieee80211com *
pd_bwfm_ic(struct device *dev)
{
	return &((struct bwfm_softc *)dev)->sc_ic;
}
