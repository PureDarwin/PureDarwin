// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PureDarwin Project
// Broadcom FullMAC PCIe 802.11ac, OpenBSD's bwfm(4) on IO80211Family

#include "IO80211Controller.h"
#include "pd_bwfm_glue.h"
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>

#include "pd_bwfm_compat.h"

class PDBwfm : public IO80211Controller
{
	OSDeclareDefaultStructors(PDBwfm)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual const OSString *newVendorString() const APPLE_KEXT_OVERRIDE;
	virtual const OSString *newModelString() const APPLE_KEXT_OVERRIDE;

private:
	void teardown();

	struct pd80211_pci fPCI;
	struct device *fDev;
	bool fAttached;
};

#define super IO80211Controller
OSDefineMetaClassAndStructors(PDBwfm, IO80211Controller)

bool PDBwfm::start(IOService *provider)
{
	IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
	struct pci_attach_args pa;

	if (pci == NULL || !super::start(provider))
		return false;
	if (!pd80211_pci_attach(&fPCI, this, pci, &pa))
		return false;

	fDev = pd_bwfm_alloc("bwfm0");
	if (fDev == NULL || !pd_bwfm_match(&pa) || pd_bwfm_attach(fDev, &pa) != 0) {
		IOLog("PDBwfm: the pci side did not attach\n");
		teardown();
		return false;
	}
	fAttached = true;

	// bwfm reads the mac address from the running firmware, so the radio needs the root fs
	if (!pd80211_wait_for_root() || pd_bwfm_attach_hook(fDev) != 0) {
		IOLog("PDBwfm: firmware did not come up, see /Library/Firmware/brcm\n");
		teardown();
		return false;
	}
	if (!attach80211(pd_bwfm_ic(fDev))) {
		teardown();
		return false;
	}
	registerService();
	return true;
}

void PDBwfm::teardown()
{
	// the handler runs bwfm on the rings, so it goes before those are freed
	pd80211_pci_stop_intrs(&fPCI);
	if (fAttached)
		pd_bwfm_detach(fDev);
	fAttached = false;
	if (fDev != NULL)
		pd_bwfm_free(fDev);
	fDev = NULL;
	pd80211_pci_detach(&fPCI);
}

void PDBwfm::stop(IOService *provider)
{
	detach80211();
	teardown();
	super::stop(provider);
}

const OSString *PDBwfm::newVendorString() const
{
	return OSString::withCString("Broadcom");
}

const OSString *PDBwfm::newModelString() const
{
	return OSString::withCString("BCM43602 802.11ac");
}

// bwfm's firmware names carry no directory
extern "C" int loadfirmware(const char *name, u_char **bufp, size_t *sizep)
{
	return pd80211_loadfirmware("brcm", name, bufp, sizep);
}
