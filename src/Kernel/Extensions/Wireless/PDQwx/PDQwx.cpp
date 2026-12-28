// SPDX-License-Identifier: MIT
// Qualcomm WCN6855 (QCNFA765) PCIe 802.11ax and WCN7850 PCIe 802.11be, OpenBSD's qwx(4) on IO80211Family

#include "IO80211Controller.h"
#include "pd_qwx_glue.h"
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>

#include "pd_qwx_compat.h"

class PDQwx : public IO80211Controller
{
	OSDeclareDefaultStructors(PDQwx)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual const OSString *newVendorString() const APPLE_KEXT_OVERRIDE;
	virtual const OSString *newModelString() const APPLE_KEXT_OVERRIDE;

private:
	void teardown();

	struct pd80211_pci fPCI;
	struct device *fDev;
	const struct pd_qw_ops *fOps;
	bool fAttached;
};

#define super IO80211Controller
OSDefineMetaClassAndStructors(PDQwx, IO80211Controller)

bool PDQwx::start(IOService *provider)
{
	IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
	struct pci_attach_args pa;
	char variant[32];
	char unit[8];

	if (pci == NULL || !super::start(provider))
		return false;
	if (!pd80211_pci_attach(&fPCI, this, pci, &pa))
		return false;

	fOps = (pa.pa_id >> 16) == 0x1107 ? &pd_qwz_ops : &pd_qwx_ops;
	snprintf(unit, sizeof(unit), "%s0", fOps->name);
	fDev = fOps->alloc(unit);
	if (fDev == NULL || !fOps->match(&pa) || fOps->attach(fDev, &pa) != 0) {
		IOLog("PDQwx: the pci side did not attach\n");
		teardown();
		return false;
	}
	fAttached = true;
	if (PE_parse_boot_argn("qwxvariant", variant, sizeof(variant)) && variant[0] != '\0') {
		IOLog("PDQwx: board variant %s\n", variant);
		fOps->set_variant(fDev, variant);
	}

	// qwx reads the mac address from the running firmware, so the radio needs the root fs
	if (!pd80211_wait_for_root() || fOps->attach_hook(fDev) != 0) {
		IOLog("PDQwx: firmware did not come up, see /Library/Firmware/%s\n", fOps->name);
		teardown();
		return false;
	}
	if (fPCI.allocSym != NULL)
		IOLog("PDQwx: firmware up, dma32 %llu KiB in use, peak %llu KiB\n",
		    fPCI.inUse / 1024, fPCI.peak / 1024);
	IOLog("PDQwx: %u interrupts by firmware up\n", fPCI.intrCount);
	if (!attach80211(fOps->ic(fDev))) {
		teardown();
		return false;
	}
	registerService();
	return true;
}

void PDQwx::teardown()
{
	if (fAttached)
		fOps->detach(fDev);
	fAttached = false;
	// the handlers run qwx on the softc, so they go before it is freed
	pd80211_pci_stop_intrs(&fPCI);
	if (fDev != NULL)
		fOps->free(fDev);
	fDev = NULL;
	pd80211_pci_detach(&fPCI);
}

void PDQwx::stop(IOService *provider)
{
	detach80211();
	teardown();
	super::stop(provider);
}

const OSString *PDQwx::newVendorString() const
{
	return OSString::withCString("Qualcomm");
}

const OSString *PDQwx::newModelString() const
{
	return OSString::withCString(fOps == &pd_qwz_ops ? "WCN7850 802.11be" : "WCN6855 802.11ax");
}

// the no-hardware check, kept out of the way unless the qwxfwtest boot-arg asks for it
class PDQwxSelfTest : public IOService
{
	OSDeclareDefaultStructors(PDQwxSelfTest)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;

private:
	static void run(void *arg, wait_result_t wr);
};

OSDefineMetaClassAndStructors(PDQwxSelfTest, IOService)

void PDQwxSelfTest::run(void *arg, wait_result_t wr)
{
	int which = (int)(uintptr_t)arg;

	if (!pd80211_wait_for_root()) {
		IOLog("qwxtest: no root file system\n");
		return;
	}
	// 1 checks wcn6855 hw2.0, 2 checks hw2.1, 3 both
	if (which & 1)
		pd_qwx_fwcheck(0);
	if (which & 2)
		pd_qwx_fwcheck(1);
}

bool PDQwxSelfTest::start(IOService *provider)
{
	int which = 0;
	thread_t thread;

	if (!PE_parse_boot_argn("qwxfwtest", &which, sizeof(which)) || which == 0)
		return false;
	if (!IOService::start(provider))
		return false;
	IOLog("qwxtest: firmware check %d queued until the root mount\n", which);
	if (kernel_thread_start(&PDQwxSelfTest::run, (void *)(uintptr_t)which, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	return true;
}

// qwx's firmware names carry no directory
extern "C" int loadfirmware(const char *name, u_char **bufp, size_t *sizep)
{
	return pd80211_loadfirmware(strncmp(name, "qwz-", 4) == 0 ? "qwz" : "qwx", name, bufp, sizep);
}
