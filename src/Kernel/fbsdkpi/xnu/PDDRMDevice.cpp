// SPDX-License-Identifier: MIT
// the iokit face of a drm-kmod gpu driver: it owns the IOPCIDevice and runs
// the linux driver's probe and attach through the fbsdkpi layer

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <pexpert/pexpert.h>
#include <kern/thread_call.h>
#include <kern/thread.h>
#include <string.h>

#include "pd_fbsd_os.h"
#include "pd_fbsd_attach.h"
#include "pd_fbsd_driver.h"
#include "pd_fbsd_xnu.h"
#include "pd_drm_fb.h"
#include "../pd_dri_cdev.h"

extern "C" const char *pd_driver_last_error(void);

// why the driver let go of the gpu, for IOGOPFramebuffer to show when it keeps the display
static void
pd_drm_note_status(IOService *gpu, const char *why)
{
	char line[224];
	const char *last = pd_driver_last_error();

	snprintf(line, sizeof(line), "%s%s%s", why, last[0] != '\0' ? ": " : "", last);
	gpu->setProperty("PDDRMStatus", line);
}

#define PDDRM_STR2(x)	#x
#define PDDRM_STR(x)	PDDRM_STR2(x)

// key bring-up lines go to serial too, the console moves to the screen partway through boot
// with debug=0x8 kprintf alone reaches serial, screen and log, IOLog too would print twice
static bool
pd_pddrm_log_kprintf(void)
{
	int debug = 0;
	return PE_parse_boot_argn("debug", &debug, sizeof(debug)) && (debug & 0x8) != 0;
}
#define PDDRM_LOG(fmt, ...) do { if (pd_pddrm_log_kprintf()) kprintf(fmt, ##__VA_ARGS__); else IOLog(fmt, ##__VA_ARGS__); } while (0)

class PDFBSD_CLASS : public IOService
{
	OSDeclareDefaultStructors(PDFBSD_CLASS);

public:
#if defined(PDDRM_OPT_IN_BOOTARG) || defined(PDDRM_OPT_OUT_BOOTARG)
	IOService *probe(IOService *provider, SInt32 *score) override;
#endif
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	void systemWillShutdown(IOOptionBits specifier) override;

private:
	bool attachLinux(void);
	static void attachLater(void *self, wait_result_t);

	IOPCIDevice *fPCI;
	void *fDevice;
	int fDelay;
};

OSDefineMetaClassAndStructors(PDFBSD_CLASS, IOService);


// an unclean stop leaves the PSP ring behind and the next create fails, so destroy rings
// through MP0 C2PMSG_64 first. False when the PSP does not answer, then the gpu is left alone.
#ifdef PDDRM_AMD_PSP
// set by gmc_v12_0.c when the firmware left an rdna 4 card with a pci bar smaller than its vram
extern "C" bool pd_amdgpu_small_bar;

static bool
pd_amd_psp_ready(IOPCIDevice *pci)
{
	// the driver itself polls MP0 C2PMSG_33 at 0x16061 on every gpu before it has read the ip discovery table
	// (mmMP0_SMN_C2PMSG_33 in amdgpu_discovery.c), and that message is 0x61 into MP0 up to PSP 14
	const IOByteCount mp0 = 0x16000 * 4;
	const IOByteCount msg64 = mp0 + 0x80 * 4, msg81 = mp0 + 0x91 * 4;
	IOMemoryMap *map = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress5,
		kIOMapInhibitCache);
	if (map == NULL)
		return false;
	// gpus before vega (polaris and older) have no psp, their register bar ends before mp0
	if (map->getLength() < msg81 + 4) {
		IOLog(PDDRM_STR(PDFBSD_CLASS) ": register bar of 0x%llx bytes ends before the psp, none to reset\n",
			(unsigned long long)map->getLength());
		map->release();
		return true;
	}
	volatile uint32_t *c64 = (volatile uint32_t *)(map->getVirtualAddress() + msg64);
	volatile uint32_t *c81 = (volatile uint32_t *)(map->getVirtualAddress() + msg81);
	uint32_t sos = *c81, before = *c64;
	bool ok = false;

	// a discrete gpu's secure os is not running at cold boot, the driver loads it
	if (sos == 0)
		ok = true;
	// the secure os reports its version in C2PMSG_81 once it runs
	else if (sos != 0xffffffff) {
		*c64 = 0x30000;
		for (int i = 0; i < 200 && (*c64 & 0x80000000) == 0; i++)
			IOSleep(10);
		ok = (*c64 & 0x80000000) != 0;
	}
	IOLog(PDDRM_STR(PDFBSD_CLASS) ": psp sos 0x%08x, destroy rings C2PMSG_64 0x%08x -> 0x%08x, %s\n",
		sos, before, *c64, sos == 0 ? "not started, the driver loads it" : ok ? "ready" : "NOT ANSWERING, leaving the gpu alone");
	map->release();
	return ok;
}
#endif

#if defined(PDDRM_OPT_IN_BOOTARG) || defined(PDDRM_OPT_OUT_BOOTARG)
// an opt-in driver stays out of the way unless its boot-arg asks for it, an opt-out one
// attaches unless its boot-arg is 0
#ifdef PDDRM_OPT_IN_BOOTARG
#define PDDRM_GATE_BOOTARG PDDRM_OPT_IN_BOOTARG
#define PDDRM_GATE_DEFAULT 0
#else
#define PDDRM_GATE_BOOTARG PDDRM_OPT_OUT_BOOTARG
#define PDDRM_GATE_DEFAULT 1
#endif
IOService *
PDFBSD_CLASS::probe(IOService *provider, SInt32 *score)
{
	int on = PDDRM_GATE_DEFAULT;
	IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);

	PE_parse_boot_argn(PDDRM_GATE_BOOTARG, &on, sizeof(on));
	// boot-arg pddrm_only=0xDDDD attaches only to that pci device id, to test one gpu of several
	int only = 0;
	if (pci != NULL && PE_parse_boot_argn("pddrm_only", &only, sizeof(only)) && only != 0 &&
	    pci->configRead16(kIOPCIConfigDeviceID) != (uint16_t)only) {
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": pddrm_only=0x%x, not attaching %04x\n", only,
		    pci->configRead16(kIOPCIConfigDeviceID));
		pci->setProperty("PDDRMStatus", "probe declined by the boot-arg pddrm_only");
		return NULL;
	}
	PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": probing %04x:%04x, %s=%d\n",
		pci != NULL ? pci->configRead16(kIOPCIConfigVendorID) : 0,
		pci != NULL ? pci->configRead16(kIOPCIConfigDeviceID) : 0, PDDRM_GATE_BOOTARG, on);
	if (on == 0) {
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": not attaching, %s=%d\n", PDDRM_GATE_BOOTARG, on);
		if (pci != NULL)
			pci->setProperty("PDDRMStatus", "probe declined by the boot-arg " PDDRM_GATE_BOOTARG);
		return NULL;
	}
#ifdef PDDRM_NV_TURING_FIRST_ID
	// Turing and later need =2, an RTX 4000 panicked. The GTX 16 cards are Turing too (TU117 0x1f80 to
	// 0x1fff, TU116 0x2180 to 0x21ff) but start without it, a 1660 Super runs the desktop
	uint16_t nvid = pci != NULL ? pci->configRead16(kIOPCIConfigDeviceID) : 0;
	bool gtx16 = (nvid & 0xff80) == 0x1f80 || (nvid & 0xff80) == 0x2180;
	if (on < 2 && nvid >= PDDRM_NV_TURING_FIRST_ID && !gtx16) {
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": not attaching to %04x, untested on RTX cards, boot with %s=2 to try it\n",
			pci->configRead16(kIOPCIConfigDeviceID), PDDRM_GATE_BOOTARG);
		pci->setProperty("PDDRMStatus", "probe declined: an RTX card needs the boot-arg " PDDRM_GATE_BOOTARG "=2");
		return NULL;
	}
#endif
	return IOService::probe(provider, score);
}
#endif

#ifdef PDDRM_INTEL_STOLEN
extern "C" void pd_i915_set_stolen(uint64_t base, uint64_t size);

// the gpu's stolen memory as the bios set it up, i915 reads it from the resource it gets
static void
pd_intel_stolen(IOPCIDevice *pci)
{
	uint64_t base = pci->configRead32(0x5c) & 0xfff00000u, size;
	uint16_t ggc = pci->configRead16(0x50);
	uint32_t gms;

	// gen11 and later keep the base in the 64 bit bdsm
	if (base == 0)
		base = ((uint64_t)pci->configRead32(0xc4) << 32) | (pci->configRead32(0xc0) & 0xfff00000u);
	// gen6 and gen7 (device ids below 0x1000): gms in ggc bits 7:3, 32 MB units.
	// gen8 and later: bits 15:8, 32 MB units below 0xf0 and 4 MB units from there
	if (pci->configRead16(kIOPCIConfigDeviceID) < 0x1000) {
		gms = (ggc >> 3) & 0x1f;
		size = (uint64_t)gms << 25;
	} else {
		gms = (ggc >> 8) & 0xff;
		size = gms < 0xf0 ? (uint64_t)gms << 25 : (uint64_t)(gms - 0xf0 + 1) << 22;
	}
	// a passed-through igd in a vm (qemu's upt mode) has no stolen memory behind it,
	// i915 then runs without stolen objects
	if (base == 0)
		size = 0;
	PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": stolen memory 0x%llx size 0x%llx (gms 0x%x)\n",
		base, size, gms);
	pd_i915_set_stolen(base, size);
}
#endif

bool
PDFBSD_CLASS::start(IOService *provider)
{
	if (!IOService::start(provider))
		return false;
	fPCI = OSDynamicCast(IOPCIDevice, provider);
	if (fPCI == NULL)
		return false;
	fPCI->retain();

	// on the power plane, so the system shutdown reaches systemWillShutdown
	static IOPMPowerState states[2] = {
		{ kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
		{ kIOPMPowerStateVersion1, kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn,
		  0, 0, 0, 0, 0, 0, 0, 0 },
	};
	PMinit();
	provider->joinPMtree(this);
	registerPowerDriver(this, states, 2);

	if (!fPCI->open(this)) {
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": cannot open the pci device\n");
		fPCI->setProperty("PDDRMStatus", "probe failed: the pci device is held by another driver");
		return false;
	}
	fPCI->setBusMasterEnable(true);
	fPCI->setMemoryEnable(true);
	fPCI->setIOEnable(true);

#ifdef PDDRM_AMD_PSP
	if (fPCI->configRead16(kIOPCIConfigVendorID) == 0x1002 && !pd_amd_psp_ready(fPCI)) {
		fPCI->setProperty("PDDRMStatus", "probe failed: the PSP does not answer");
		fPCI->close(this);
		return false;
	}
#endif

#ifdef PDDRM_INTEL_STOLEN
	if (fPCI->configRead16(kIOPCIConfigVendorID) == 0x8086)
		pd_intel_stolen(fPCI);
#endif

	// boot-arg pddrm_delay=N attaches the linux driver N seconds later, so networking and the log
	// saver are up before a gpu that can take the machine down
	int delay = 0;
	if (PE_parse_boot_argn("pddrm_delay", &delay, sizeof(delay)) && delay > 0) {
		thread_t thread;

		fDelay = delay;
		retain();
		// its own thread like a driver start, a thread call worker is meant for short callbacks
		if (kernel_thread_start(&PDFBSD_CLASS::attachLater, this, &thread) == KERN_SUCCESS) {
			PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": pddrm_delay=%d, attaching in %d s\n", delay, delay);
			fPCI->setProperty("PDDRMStatus", "attach delayed by pddrm_delay");
			thread_deallocate(thread);
			return true;
		}
		release();
	}
	return attachLinux();
}

void
PDFBSD_CLASS::attachLater(void *self, wait_result_t)
{
	PDFBSD_CLASS *dev = (PDFBSD_CLASS *)self;

	IOSleep((unsigned)dev->fDelay * 1000);
	if (!dev->attachLinux())
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": delayed attach failed\n");
	dev->release();
	thread_terminate(current_thread());
}

// nvidia's firmware puts the boot screen in BAR 2, 16 MB in, and nouveau gives that BAR its own page tables. A write
// from the console then faults, and from Turing on the BAR takes no writes at all after a fault
static void
pd_nvidia_quiet_console(IOPCIDevice *gpu)
{
	OSIterator *clients = gpu->getClientIterator();
	OSObject *client;

	while (clients != NULL && (client = clients->getNextObject()) != NULL) {
		IOService *fb = OSDynamicCast(IOService, client);

		if (fb != NULL && strcmp(fb->getMetaClass()->getClassName(), "IOGOPFramebuffer") == 0)
			fb->callPlatformFunction("PDGOPStopDrawing", true, NULL, NULL, NULL, NULL);
	}
	OSSafeReleaseNULL(clients);
}

bool
PDFBSD_CLASS::attachLinux(void)
{
	pdos_xnu_init();
	if (fPCI->configRead16(kIOPCIConfigVendorID) == 0x10de)
		pd_nvidia_quiet_console(fPCI);

	PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": attaching the linux driver\n");
	// one attach at a time across every driver on the shared layer
	pd_fbsd_driver_enter(pd_fbsd_driver_record());
	fDevice = pd_fbsd_attach_pci_device(fPCI);
	pd_fbsd_driver_leave();
	if (fDevice == NULL) {
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": the linux driver did not attach\n");
		const char *last = pd_driver_last_error();
		bool bios = strnstr(last, "bios", 224) != NULL || strnstr(last, "BIOS", 224) != NULL;
		const char *why = bios ? "VBIOS read failed" : "probe failed";
#ifdef PDDRM_AMD_PSP
		if (pd_amdgpu_small_bar)
			why = "probe failed, turn on Above 4G Decoding and Resizable BAR in the firmware setup";
#endif
		PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": %s\n", why);
		pd_drm_note_status(fPCI, why);
		// a program would take the dead card for a working one
		pd_dri_remove_pci_nodes(fPCI->getBusNumber(), fPCI->getDeviceNumber(), fPCI->getFunctionNumber());
		fPCI->close(this);
		return false;
	}
	PDDRM_LOG(PDDRM_STR(PDFBSD_CLASS) ": attached\n");
	fPCI->setProperty("PDDRMStatus", "attached, no display lit yet");
	registerService();
	return true;
}

// the linux driver's shutdown leaves the gpu firmware ready for the next boot
void
PDFBSD_CLASS::systemWillShutdown(IOOptionBits specifier)
{
	if (fDevice != NULL) {
		// the scanout buffer goes before the driver puts the gpu to rest
		if (pd_drm_fb != NULL)
			pd_drm_fb->release();
		IOLog(PDDRM_STR(PDFBSD_CLASS) ": shutting the gpu down\n");
		pd_fbsd_shutdown_device(fDevice);
		IOLog(PDDRM_STR(PDFBSD_CLASS) ": gpu shut down\n");
	}
	IOService::systemWillShutdown(specifier);
}

void
PDFBSD_CLASS::stop(IOService *provider)
{
	// detaching a gpu driver is not supported yet, the device stays up
	if (fPCI != NULL) {
		fPCI->close(this);
		OSSafeReleaseNULL(fPCI);
	}
	IOService::stop(provider);
}
