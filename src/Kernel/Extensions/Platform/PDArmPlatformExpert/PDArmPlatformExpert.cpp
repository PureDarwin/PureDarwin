// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include "PDArmCPU.h"
#include "PDArmGIC.h"
#include "PDAppleAIC.h"
#include "PDBcm2835IC.h"
#include "PDArmGICController.h"
#include "PDSun50iUSB.h"
#include "PDSun50iWatchdog.h"
#include "PDTegraWatchdog.h"
#include "PDPerfControl.h"
#include "PDQcomEPSS.h"
#include "PDSun60iDVFS.h"
#include "PDSun60iSDIO.h"

class PDArmPlatformExpert : public IODTPlatformExpert
{
	OSDeclareDefaultStructors(PDArmPlatformExpert)

private:
	PDArmCPU *bootCPU;
	IOService *fFramebufferNub;
	IOMemoryMap *fRTCMap;
	volatile uint32_t *fRTC;
	thread_call_t fRTCPublish;
	// pdtime=SECONDS on boards without an rtc driver: the calendar at boot, counted on from uptime
	long fBootSecs;

public:
	IOService *probe(IOService *provider, SInt32 *score) APPLE_KEXT_OVERRIDE;
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	void processTopLevel(IORegistryEntry *root) APPLE_KEXT_OVERRIDE;
	const char *deleteList(void) APPLE_KEXT_OVERRIDE;
	const char *excludeList(void) APPLE_KEXT_OVERRIDE;
	bool getMachineName(char *name, int maxLength) APPLE_KEXT_OVERRIDE;
	bool getModelName(char *name, int maxLength) APPLE_KEXT_OVERRIDE;
	bool getTargetName(char *name, int maxLength) APPLE_KEXT_OVERRIDE;
	bool getProductName(char *name, int maxLength) APPLE_KEXT_OVERRIDE;
	long getGMTTimeOfDay(void) APPLE_KEXT_OVERRIDE;
	void setGMTTimeOfDay(long secs) APPLE_KEXT_OVERRIDE;

protected:
	virtual bool initPlatformInterrupts(void);
	virtual void initPlatformInterruptsLate(void);
	virtual const char *platformModelName(void);
	void publishBcm283xFramebuffer(void);
	void startQemuRTC(void);
	static void publishRTC(thread_call_param_t self, thread_call_param_t);
	void publishSocNubs(void);
	void publishBusNubs(IORegistryEntry *bus);
};

static bool pd_platform_is_bcm283x(void);

#if defined(__arm64__)
// without a handler reboot(2) returned to a torn-down userland and the board sat there,
// while panics keep the old behaviour so their output stays on the console
static int
pdArmHaltRestart(unsigned int type)
{
	uint32_t log = 0;

	if (PE_parse_boot_argn("pdhaltlog", &log, sizeof(log)) && log != 0)
		IOLog("pdhaltlog: psci handler, type %u\n", type);
	if (type == kPEHaltCPU) return PDArmCPU::systemReset(true);
	if (type != kPERestartCPU && type != kPEPanicRestartCPU && type != kPEPanicRestartCPUNoCallouts)
		return -1;
	PDSun50iWatchdog_arm();
	PDArmCPU::systemReset(false);
	// psci returned: an allwinner watchdog, when the board has one, resets it instead
	PDSun50iWatchdog_reset();
	return -1;
}
#endif

#define super IODTPlatformExpert
OSDefineMetaClassAndStructors(PDArmPlatformExpert, IODTPlatformExpert);

IOService *
PDArmPlatformExpert::probe(IOService *provider, SInt32 *score)
{
	IOService *result = super::probe(provider, score);
	if (result != 0 && score != 0) *score = 10000;
	return result;
}

static bool pd_e_cores_are_fast(void);

bool
PDArmPlatformExpert::start(IOService *provider)
{
	if (!super::start(provider)) return false;
	registerService();

	if (!initPlatformInterrupts()) return false;

	// One IOCPU per processor in xnu's topology.
	// The boot CPU finishes its setup here, the others wait for PE_cpu_start() to power them on
	{
		const ml_topology_info_t *topo = ml_get_topology_info();
		unsigned int ncpu = (topo != NULL) ? topo->num_cpus : 1;

		PDArmCPU::setCPUCount(ncpu);

		for (unsigned int i = 0; i < ncpu; i++) {
			PDArmCPU *cpu = new PDArmCPU;
			uint32_t phys_id = (topo != NULL) ? topo->cpus[i].phys_id : 0;

			if (cpu == NULL) return false;
			cpu->init();
			// attach(0) would make a cpu the IOService root and unbalance the root busy count
			cpu->attach(this);
			if (!cpu->startForCPU(i, phys_id, i == 0)) return false;
			if (i == 0) bootCPU = cpu;
		}
		IOLog("PDArmPlatformExpert: %u processor(s)\n", ncpu);
	}
	if (bootCPU == NULL) return false;

	initPlatformInterruptsLate();

	publishBcm283xFramebuffer();
	startQemuRTC();

#if defined(__arm64__)
	pd_perfcontrol_start(pd_e_cores_are_fast());
	PDSun60iDVFS_start();
	PDQcomEPSS_start();
	PE_halt_restart = pdArmHaltRestart;
	if (PDSun50i_isPlatform()) {
		PDSun50iWatchdog_start();
		PDSun50iMMC_publish(this);
		if (PDSun50iUSB_init())
			PDSun50iUSB_publish(this);
	} else {
		publishSocNubs();
		PDSun50iWatchdog_startFromDeviceTree();
		PDTegraWatchdog_startFromDeviceTree();
		PDSun60iSDIO_start();
	}
#endif

	return true;
}

#if defined(__arm64__)
// true when a nul-separated compatible list names want
static bool
pd_compat_has(OSData *compat, const char *want)
{
	const char *s = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;
	unsigned int len = compat != NULL ? compat->getLength() : 0;

	for (unsigned int o = 0; s != NULL && o < len; o += strnlen(s + o, len - o) + 1) {
		if (strncmp(s + o, want, len - o) == 0) {
			return true;
		}
	}
	return false;
}

// a node whose children the platform expert publishes. like openbsd's simplebus, the qualcomm
// wrappers firmware already set up count as buses: a geni qup's serial engines, and the
// snps,dwc3 core inside a dwc3 wrapper
static bool
pd_is_bus(IORegistryEntry *entry)
{
	OSData *compat = OSDynamicCast(OSData, entry->getProperty("compatible"));

	return pd_compat_has(compat, "simple-bus") || pd_compat_has(compat, "qcom,geni-se-qup") ||
	    pd_compat_has(compat, "qcom,dwc3");
}

// a board's own devices, imported from its tree by the loader. configure() stops at the root's
// children and the peripherals sit on a bus, some on one nested inside it
void
PDArmPlatformExpert::publishBusNubs(IORegistryEntry *bus)
{
	OSIterator *iter = bus->getChildIterator(gIODTPlane);
	IORegistryEntry *child;

	// a nested bus first: the nub made for an entry takes over its place in the tree, and the
	// entry it replaced is left with no children to publish
	while (iter != NULL && (child = (IORegistryEntry *)iter->getNextObject()) != NULL) {
		if (pd_is_bus(child)) {
			publishBusNubs(child);
		}
	}
	OSSafeReleaseNULL(iter);
	IOLog("PDArmPlatformExpert: publishing the devices on %s\n", bus->getName(gIODTPlane));
	createNubs(this, IODTFindMatchingEntries(bus, kIODTExclusive, NULL));
}

void
PDArmPlatformExpert::publishSocNubs(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	OSIterator *iter = root != NULL ? root->getChildIterator(gIODTPlane) : NULL;
	IORegistryEntry *child;

	while (iter != NULL && (child = (IORegistryEntry *)iter->getNextObject()) != NULL) {
		if (!pd_is_bus(child)) {
			continue;
		}
		publishBusNubs(child);
	}
	OSSafeReleaseNULL(iter);
	OSSafeReleaseNULL(root);

	// apple socs: arm-io is no simple-bus, so publish the devices a driver here handles
	static const char *const apple_devices[] = { "/arm-io/ans" };
	for (unsigned int i = 0; i < sizeof(apple_devices) / sizeof(apple_devices[0]); i++) {
		IORegistryEntry *dev = IORegistryEntry::fromPath(apple_devices[i], gIODTPlane);
		OSArray *one = dev != NULL ? OSArray::withObjects((const OSObject **)&dev, 1) : NULL;
		OSCollectionIterator *it = one != NULL ? OSCollectionIterator::withCollection(one) : NULL;
		// createNubs() releases the iterator it is given
		if (it != NULL) {
			IOLog("PDArmPlatformExpert: publishing %s\n", apple_devices[i]);
			createNubs(this, it);
		}
		OSSafeReleaseNULL(one);
		OSSafeReleaseNULL(dev);
	}
}
#endif

// QEMU virt's PL031 at 0x09010000 counts seconds since 1970 from the host clock. Without an IORTC
// the calendar starts at 1970 and IOKitInitializeTime waits 30 s for one
#define PD_QEMU_PL031_PHYS 0x09010000ULL
#define PD_PL031_DR 0       // data: current seconds
#define PD_PL031_LR 2       // load: set seconds

void
PDArmPlatformExpert::startQemuRTC(void)
{
	IORegistryEntry *armio = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
	OSData *type = armio != NULL ? OSDynamicCast(OSData, armio->getProperty("device_type")) : NULL;
	IOMemoryDescriptor *md;

	if (type == NULL || strncmp((const char *)type->getBytesNoCopy(), "qemuvirt-io", type->getLength()) != 0) {
		OSSafeReleaseNULL(armio);
		bool have_time = PE_parse_boot_argn("pdtime", &fBootSecs, sizeof(fBootSecs)) && fBootSecs > 0;
		if (have_time)
			IOLog("PDArmPlatformExpert: calendar from pdtime %ld\n", fBootSecs);
		// no RTC driver for anything but qemu's pl031, so IORTC is published at once and
		// IOKitInitializeTime does not wait 30 s for it. The calendar comes from pdtime or starts at 1970
		publishResource("IORTC", this);
		return;
	} else {
		OSSafeReleaseNULL(armio);
		md = IOMemoryDescriptor::withPhysicalAddress(PD_QEMU_PL031_PHYS, 0x1000, kIODirectionInOut);
		if (md == NULL) {
			return;
		}
		fRTCMap = md->map(kIOMapInhibitCache);
		md->release();
		if (fRTCMap == NULL) {
			return;
		}
		fRTC = (volatile uint32_t *)fRTCMap->getVirtualAddress();
	}
	// Root mount relied on the 30 s IOKitInitializeTime spent waiting for this: APFS still holds the
	// container a few seconds after IOKit goes quiet, so IORTC is published 10 s later
	{
		uint64_t deadline;

		fRTCPublish = thread_call_allocate(&PDArmPlatformExpert::publishRTC, this);
		if (fRTCPublish == NULL) {
			publishResource("IORTC", this);
			return;
		}
		clock_interval_to_deadline(10, kSecondScale, &deadline);
		thread_call_enter_delayed(fRTCPublish, deadline);
	}
}

void
PDArmPlatformExpert::publishRTC(thread_call_param_t self, thread_call_param_t)
{
	PDArmPlatformExpert *pe = (PDArmPlatformExpert *)self;

	pe->publishResource("IORTC", pe);
}

long
PDArmPlatformExpert::getGMTTimeOfDay(void)
{
	uint64_t ns;

	if (fRTC != NULL)
		return (long)fRTC[PD_PL031_DR];
	if (fBootSecs == 0)
		return 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return fBootSecs + (long)(ns / NSEC_PER_SEC);
}

void
PDArmPlatformExpert::setGMTTimeOfDay(long secs)
{
	uint64_t ns;

	if (fRTC != NULL) {
		fRTC[PD_PL031_LR] = (uint32_t)secs;
	} else if (fBootSecs != 0) {
		absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
		fBootSecs = secs - (long)(ns / NSEC_PER_SEC);
	}
}

/*
 * Firmware framebuffers are described by boot_args rather than an
 * architecture-specific device-tree node. Publish a matching nub whenever the
 * loader supplied valid geometry. This covers both the Pi framebuffer and
 * QEMU's GOP-backed ramfb.
 */
void
PDArmPlatformExpert::publishBcm283xFramebuffer(void)
{
	PE_Video console;
	IOService *nub = NULL;

	if (fFramebufferNub != NULL) return;

	if (getConsoleInfo(&console) != kIOReturnSuccess ||
	    console.v_baseAddr == 0 || console.v_width == 0 || console.v_height == 0) {
		IOLog("PDArmPlatformExpert: no boot framebuffer to publish\n");
		return;
	}

	nub = OSTypeAlloc(IOPlatformDevice);
	if (nub == NULL) goto fail;
	if (!nub->init()) goto fail;
	nub->setName("framebuffer");
	if (!nub->attach(this)) goto fail;

	fFramebufferNub = nub;
	nub->registerService();
	IOLog("PDArmPlatformExpert: published framebuffer nub, %ux%u\n",
	    (unsigned)console.v_width, (unsigned)console.v_height);
	return;

fail:
	IOLog("PDArmPlatformExpert: could not publish the framebuffer nub\n");
	OSSafeReleaseNULL(nub);
}

static bool pd_platform_is_bcm283x(void);
static bool sPDVirtualMac;
static char sPDAcpiModel[64];

// a VirtualMac2,1's identity as a 26.6.2 Virtualization.framework guest shows it (pd-ref ioreg).
// pad 32 is a fixed 32 byte field, 0 a plain C string, word a 32-bit value
struct PDIdentityProp {
	const char *key, *str;
	uint32_t pad, word;
};

static const PDIdentityProp kPDVirtualMacRoot[] = {
	{ "target-sub-type", "VMA2MACOSAP", 0, 0 },
	{ "platform-name", "vmapple2", 32, 0 },
	{ "manufacturer", "Apple Inc.", 0, 0 },
	{ "model-number", "VM0001", 32, 0 },
	{ "region-info", "LL/A", 32, 0 },
	{ "device_type", "bootrom", 0, 0 },
};

static const PDIdentityProp kPDVirtualMacProduct[] = {
	{ "product-name", "Apple Virtual Machine 1", 0, 0 },
	{ "product-description", "virtual machine for ARM-v8.4 with Apple Silicon extensions", 0, 0 },
	{ "product-soc-name", "Apple M1 (Virtual)", 0, 0 },
	{ "sub-product-type", "VirtualMac2,1", 0, 0 },
	{ "fdr-product-type", "VirtualMac2,1", 0, 0 },
	{ "unique-model", "VMA2MACOSAP", 0, 0 },
	{ "compatible-app-variant", "MacFamily20,1", 0, 0 },
	{ "compatible-device-fallback", "iPad8,6", 0, 0 },
	{ "app-macho-architecture", "arm64", 0, 0 },
	{ "partition-style", "macOS", 0, 0 },
	{ "graphics-featureset-class", "APPLE7", 0, 0 },
	{ "graphics-featureset-fallbacks", "APPLE6:APPLE5:APPLE4:APPLE3:APPLE3v1:APPLE2:APPLE1:GLES2,0", 0, 0 },
	{ "allow-hactivation", NULL, 0, 1 },
	{ "has-virtualization", NULL, 0, 1 },
	{ "allow-32bit-apps", NULL, 0, 1 },
};

static void
pd_set_identity(IORegistryEntry *e, const PDIdentityProp *props, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		char buf[64] = {};
		OSData *d;

		if (props[i].str == NULL) {
			d = OSData::withBytes(&props[i].word, sizeof(props[i].word));
		} else if (props[i].pad != 0) {
			strlcpy(buf, props[i].str, sizeof(buf));
			d = OSData::withBytes(buf, props[i].pad);
		} else {
			d = OSData::withBytes(props[i].str, (unsigned)strlen(props[i].str) + 1);
		}
		if (d == NULL) continue;
		e->setProperty(props[i].key, d);
		d->release();
	}
}

// the loader's root on an ACPI boot: compatible "ACPI", model the SMBIOS machine name
static bool
pd_root_is_acpi(IORegistryEntry *root)
{
	OSData *c = OSDynamicCast(OSData, root->getProperty("compatible"));

	return c != NULL && c->getLength() >= 5 && memcmp(c->getBytesNoCopy(), "ACPI", 5) == 0;
}

// QEMU virt: an ACPI root whose model is still the "ACPI" placeholder (QEMU's SMBIOS, or an
// older loader), or a carried-over linux,dummy-virt
static bool
pd_root_is_qemu(IORegistryEntry *root)
{
	OSData *c = OSDynamicCast(OSData, root->getProperty("compatible"));
	OSData *m = OSDynamicCast(OSData, root->getProperty("model"));

	if (c == NULL || c->getLength() == 0) return false;
	if (pd_root_is_acpi(root))
		return m == NULL || m->getLength() < 5 || memcmp(m->getBytesNoCopy(), "ACPI", 5) == 0 ||
		    memcmp(m->getBytesNoCopy(), "QEMU", 4) == 0;
	return pd_compat_has(c, "linux,dummy-virt");
}

// the marketing name of the SoC an ACPI board's own tree lists, which xnu-loader carries as
// pd,board-compatible because the root's compatible stays "ACPI"
static const char *
pd_board_soc_name(IORegistryEntry *root)
{
	static const struct { const char *compatible, *name; } socs[] = {
		{ "qcom,x1e80100", "Snapdragon X Elite" },
		{ "qcom,sc8280xp", "Snapdragon 8cx Gen 3" },
	};
	OSData *c = OSDynamicCast(OSData, root->getProperty("pd,board-compatible"));

	for (size_t i = 0; c != NULL && i < sizeof(socs) / sizeof(socs[0]); i++) {
		if (pd_compat_has(c, socs[i].compatible)) return socs[i].name;
	}
	return NULL;
}

// the sc8280xp's A78Cs are close to its X1Cs, so its default work goes to the X1Cs first
static bool
pd_e_cores_are_fast(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	OSData *c = root != NULL ? OSDynamicCast(OSData, root->getProperty("pd,board-compatible")) : NULL;
	bool fast = c != NULL && pd_compat_has(c, "qcom,sc8280xp");

	OSSafeReleaseNULL(root);
	return fast;
}

static size_t
pd_min(size_t a, size_t b)
{
	return a < b ? a : b;
}

// a board's name from its own tree: the model, else the first compatible entry
static bool
pd_board_name(IORegistryEntry *root, char *out, size_t len)
{
	OSData *m = OSDynamicCast(OSData, root->getProperty("model"));
	OSData *c = OSDynamicCast(OSData, root->getProperty("compatible"));

	out[0] = '\0';
	if (m != NULL && m->getLength() > 1)
		strlcpy(out, (const char *)m->getBytesNoCopy(), pd_min(len, (size_t)m->getLength() + 1));
	else if (c != NULL && c->getLength() > 1)
		strlcpy(out, (const char *)c->getBytesNoCopy(), pd_min(len, (size_t)c->getLength() + 1));
	return out[0] != '\0';
}

static void
pd_set_string(IORegistryEntry *e, const char *key, const char *val)
{
	OSData *d = OSData::withBytes(val, (unsigned)strlen(val) + 1);

	if (d == NULL) return;
	e->setProperty(key, d);
	d->release();
}

void
PDArmPlatformExpert::processTopLevel(IORegistryEntry *root)
{
	super::processTopLevel(root);
	if (root == NULL || pd_platform_is_bcm283x()) return;

	// a real board keeps its tree's identity, target-type and /product name come from it too
	if (!pd_root_is_qemu(root) && !pd_root_is_acpi(root)) {
		char name[64], first[64] = "";
		OSData *c = OSDynamicCast(OSData, root->getProperty("compatible"));

		// an apple soc's tree already carries its own target-type and product node
		if (c != NULL && pd_compat_has(c, "AppleARM")) return;
		if (c != NULL && c->getLength() > 1)
			strlcpy(first, (const char *)c->getBytesNoCopy(), pd_min(sizeof(first), (size_t)c->getLength() + 1));
		if (first[0] != '\0' && root->getProperty("target-type") == NULL) pd_set_string(root, "target-type", first);
		if (!pd_board_name(root, name, sizeof(name))) return;

		IORegistryEntry *product = IORegistryEntry::fromPath("/product", gIODTPlane);
		if (product != NULL) {
			pd_set_string(product, "product-name", name);
			product->release();
		}
		return;
	}

	// an ACPI machine (X13s, X Elite) is named by the loader's SMBIOS model, taken before the
	// identity below replaces it, hw.model and /product's product-name show it
	if (!pd_root_is_qemu(root)) pd_board_name(root, sPDAcpiModel, sizeof(sPDAcpiModel));

	// QEMU virt stands in for Apple's virtual platform: MobileGestalt's hardware model (and
	// mobileactivationd's hactivation) comes from the root target-type, as on a VMA2MACOS guest.
	// An ACPI machine keeps the same identity underneath, it has no product type of its own
	if (root->getProperty("target-type") == NULL) pd_set_string(root, "target-type", "VMA2MACOS");

	// MobileGestalt's ProductType is nil without the rest of a VirtualMac2,1's identity
	// and apsd throws on the nil
	{
		static const char compat[] = "VMA2MACOSAP\0VirtualMac2,1\0AppleVirtualPlatformARM";
		OSData *c = OSData::withBytes(compat, sizeof(compat));
		OSData *m = OSData::withBytes("VirtualMac2,1", sizeof("VirtualMac2,1"));

		if (c != NULL) root->setProperty("compatible", c);
		if (m != NULL) root->setProperty("model", m);
		OSSafeReleaseNULL(c);
		OSSafeReleaseNULL(m);
		pd_set_identity(root, kPDVirtualMacRoot, sizeof(kPDVirtualMacRoot) / sizeof(kPDVirtualMacRoot[0]));
		IORegistryEntry *product = IORegistryEntry::fromPath("/product", gIODTPlane);
		if (product != NULL) {
			pd_set_identity(product, kPDVirtualMacProduct, sizeof(kPDVirtualMacProduct) / sizeof(kPDVirtualMacProduct[0]));
			if (sPDAcpiModel[0] != '\0') pd_set_string(product, "product-name", sPDAcpiModel);
			if (const char *soc = pd_board_soc_name(root)) pd_set_string(product, "product-soc-name", soc);
			product->release();
		}
		sPDVirtualMac = true;
	}
}

const char *
PDArmPlatformExpert::deleteList(void)
{
	return "('pd-delete-none')";
}

const char *
PDArmPlatformExpert::excludeList(void)
{
	return NULL;
}

bool
PDArmPlatformExpert::getMachineName(char *name, int maxLength)
{
	if (name == 0 || maxLength <= 0) return false;
	strlcpy(name, "arm64", (size_t)maxLength);
	return true;
}

bool
PDArmPlatformExpert::getTargetName(char *name, int maxLength)
{
	if (name == 0 || maxLength <= 0) return false;
	if (!sPDVirtualMac) return getModelName(name, maxLength);
	strlcpy(name, "VMA2MACOSAP", (size_t)maxLength);
	return true;
}

// hw.model on arm64 macos reads the product name, which IODTPlatformExpert takes from getMachineName
bool
PDArmPlatformExpert::getProductName(char *name, int maxLength)
{
	return getModelName(name, maxLength);
}

bool
PDArmPlatformExpert::getModelName(char *name, int maxLength)
{
	if (name == 0 || maxLength <= 0) return false;
	strlcpy(name, platformModelName(), (size_t)maxLength);
	return true;
}

/*
 * True when the device tree describes a Broadcom BCM283x board. The 64-bit
 * build serves both QEMU virt (GICv3) and the Raspberry Pi (legacy ARMCTRL),
 * so the interrupt controller has to be chosen at runtime: writing
 * ICC_SRE_EL1 on a Pi is an undefined instruction and panics the kernel.
 */
static bool
pd_platform_is_bcm283x(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	bool isBcm = false;

	if (root == NULL) return false;

	OSData *compat = OSDynamicCast(OSData, root->getProperty("compatible"));
	if (compat != NULL) {
		const char *str = (const char *)compat->getBytesNoCopy();
		unsigned len = compat->getLength();

		/* "compatible" is a list of NUL-separated strings. */
		for (unsigned i = 0; str != NULL && i < len; ) {
			const char *entry = str + i;
			unsigned remain = len - i;

			if (strncmp(entry, "raspberrypi", 11) == 0 ||
			    strncmp(entry, "bcm2837", 7) == 0 ||
			    strncmp(entry, "bcm2835", 7) == 0) {
				isBcm = true;
				break;
			}
			unsigned n = 0;
			while (n < remain && entry[n] != '\0') n++;
			i += n + 1;
		}
	}
	root->release();
	return isBcm;
}

bool
PDArmPlatformExpert::initPlatformInterrupts(void)
{
	/* BCM2835 has the legacy ARMCTRL controller; the QEMU GIC mapping is
	 * invalid on the Pi Zero. Mask every source now, before PDArmCPU installs
	 * the CPU interrupt handler: ARMCTRL has no end-of-interrupt, so anything
	 * the booter left enabled would re-enter forever once delivery starts. */
	if (pd_platform_is_bcm283x()) {
		if (!PDBcm2835IC_maskAll()) {
			IOLog("PDArmPlatformExpert: could not reach the BCM2835 interrupt "
			    "controller\n");
			return false;
		}
		return true;
	}
	if (!PDArmGIC_init()) {
		IORegistryEntry *gic = IORegistryEntry::fromPath("/arm-io/gic", gIODTPlane);
		if (gic != NULL) {
			gic->release();
			IOLog("PDArmPlatformExpert: failed to initialize /arm-io/gic\n");
			return false;
		}
	}
	return true;
}

void
PDArmPlatformExpert::initPlatformInterruptsLate(void)
{
	/* The CPU interrupt controller exists by now, so the ARMCTRL controller
	 * can attach to it and start dispatching. */
	if (pd_platform_is_bcm283x()) {
		if (!PDBcm2835IC_init()) {
			IOLog("PDArmPlatformExpert: BCM2835 interrupt controller unavailable; "
			    "device interrupts will not be delivered\n");
		}
		return;
	}
	PDArmGICController_init();
}

const char *
PDArmPlatformExpert::platformModelName(void)
{
	static char sModel[64];
	IORegistryEntry *root;

	if (sPDAcpiModel[0] != '\0') return sPDAcpiModel;
	if (sPDVirtualMac) return "VirtualMac2,1";
	if (sModel[0] != '\0') return sModel;

	// a board's own device tree names it in the root's model or first compatible entry
	root = IORegistryEntry::fromPath("/", gIODTPlane);
	if (root != NULL) {
		if (!pd_root_is_qemu(root)) pd_board_name(root, sModel, sizeof(sModel));
		root->release();
	}
	return sModel[0] != '\0' ? sModel : "QEMU Virtual ARM64";
}

/*
 * Apple SoCs. The device tree root of every one of them carries "AppleARM" in
 * its compatible property, alongside the board and product names, so a single
 * personality covers the family.
 */
class PDAppleARMPlatformExpert : public PDArmPlatformExpert
{
	OSDeclareDefaultStructors(PDAppleARMPlatformExpert)

protected:
	bool initPlatformInterrupts(void) APPLE_KEXT_OVERRIDE;
	void initPlatformInterruptsLate(void) APPLE_KEXT_OVERRIDE;
	const char *platformModelName(void) APPLE_KEXT_OVERRIDE;
};

#undef super
#define super PDArmPlatformExpert
OSDefineMetaClassAndStructors(PDAppleARMPlatformExpert, PDArmPlatformExpert);

bool
PDAppleARMPlatformExpert::initPlatformInterrupts(void)
{
	/* The AIC attaches to the CPU's interrupt controller; see the late hook. */
	return true;
}

void
PDAppleARMPlatformExpert::initPlatformInterruptsLate(void)
{
	if (!PDAppleAIC_init()) {
		IOLog("PDAppleARMPlatformExpert: no interrupt controller; "
		    "device interrupts will not be delivered\n");
	}
}

const char *
PDAppleARMPlatformExpert::platformModelName(void)
{
	return "Apple ARM";
}
