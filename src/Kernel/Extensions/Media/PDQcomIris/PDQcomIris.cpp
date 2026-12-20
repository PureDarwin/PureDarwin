// PDQcomIris.cpp - Qualcomm video decoder: matching, the backend, the SMMU's resources, the report
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOPlatformExpert.h>
#include <pexpert/pexpert.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <stdarg.h>

#include "PDQcomIris.h"
#include "PDQcomIrisSc8280xp.h"

OSDefineMetaClassAndStructors(PDQcomIris, IOService);
OSDefineMetaClassAndAbstractStructors(IrisBackend, OSObject);

// the backends, by the compatible string of the matched node. One so far
static const struct {
	const char *compatible;
	IrisBackend *(*make)(void);
} kBackends[] = {
	{ "qcom,sc8280xp-iris", &IrisSc8280xp::make },
};

static PDQcomIris *sIris;

static int
reportSysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
	if (sIris == NULL)
		return ENODEV;
	return sIris->copyReport(req);
}

SYSCTL_PROC(_machdep, OID_AUTO, pdiris_report, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 0, reportSysctl, "A",
    "The video decoder's log of the decode sessions open together, packets included");

// the backend for the first string of the node's compatible list that kBackends names
static IrisBackend *
backendFor(IOService *provider, const char **which)
{
	OSData *compat = OSDynamicCast(OSData, provider->getProperty("compatible"));
	const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

	for (size_t o = 0; c != NULL && o < compat->getLength(); o += strnlen(c + o, compat->getLength() - o) + 1)
		for (size_t i = 0; i < sizeof(kBackends) / sizeof(kBackends[0]); i++)
			if (strncmp(c + o, kBackends[i].compatible, compat->getLength() - o) == 0) {
				*which = kBackends[i].compatible;
				return kBackends[i].make();
			}
	return NULL;
}

bool
PDQcomIris::start(IOService *provider)
{
	uint32_t off = 0, floor = 0, top = 0;
	const char *which = NULL;

	if (PE_parse_boot_argn("pdiris_disable", &off, sizeof(off)) && off) {
		IOLog("PDQcomIris: disabled by pdiris_disable\n");
		return false;
	}
	if (!IOService::start(provider))
		return false;
	fProvider = provider;
	fHwLock = IOLockAlloc();
	fLock = IOLockAlloc();
	fReportLock = IOLockAlloc();
	fReport = (char *)IOMallocData(kIrisReportBytes);
	fDeferred = (char *)IOMallocData(kIrisDeferBytes);
	if (fHwLock == NULL || fLock == NULL || fReportLock == NULL || fReport == NULL)
		return false;
	fReport[0] = 0;
	fSmr = fBank = -1;
	// a once call: thread_call_cancel_wait then also waits for a run already in progress when it
	// cancels a pending one (a normal call does not, thread_call.c)
	fIdleCall = thread_call_allocate_with_options(&PDQcomIris::streamIdle, this, THREAD_CALL_PRIORITY_HIGH, THREAD_CALL_OPTIONS_ONCE);
	if (fIdleCall == NULL)
		return false;

	fChip = backendFor(provider, &which);
	if (fChip == NULL) {
		IOLog("PDQcomIris: %s: no backend for its compatible strings\n", provider->getName());
		return false;
	}
	if (!fChip->attach(this, provider)) {
		IOLog("PDQcomIris: %s: the %s backend could not attach\n", provider->getName(), which);
		OSSafeReleaseNULL(fChip);
		return false;
	}
	fChip->iovaWindow(&floor, &top);
	fIovaFloor = floor;
	fIovaUnits = top > floor ? (top - floor) >> 16 : 0;
	fIovaMap = fIovaUnits != 0 ? (uint8_t *)IOMallocData((fIovaUnits + 7) / 8) : NULL;
	if (fIovaMap != NULL)
		bzero(fIovaMap, (fIovaUnits + 7) / 8);
	if (fIovaMap == NULL) {
		fChip->detach();
		OSSafeReleaseNULL(fChip);
		return false;
	}

	sIris = this;
	sysctl_register_oid(&sysctl__machdep_pdiris_report);
	fSysctl = true;
	registerService();
	IOLog("PDQcomIris: matched %s (%s), idle until a decode session opens\n", provider->getName(), which);
	return true;
}

void
PDQcomIris::stop(IOService *provider)
{
	// sysctl_unregister_oid returns only once every report read already running has finished
	// (kern_newsysctl.c waits for the oid's reference count), so sIris is not read after this
	if (fSysctl) {
		sysctl_unregister_oid(&sysctl__machdep_pdiris_report);
		fSysctl = false;
	}
	sIris = NULL;
	if (fHwLock != NULL) {
		IOLockLock(fHwLock);
		fStopping = true;
		IOLockUnlock(fHwLock);
	}
	// the idle suspend takes fHwLock, so it is waited for outside it
	if (fIdleCall != NULL) {
		thread_call_cancel_wait(fIdleCall);
		thread_call_free(fIdleCall);
		fIdleCall = NULL;
	}
	if (fHwLock != NULL) {
		// a call in progress finishes first
		IOLockLock(fHwLock);
		if (fChip != NULL && fIovaMap != NULL)
			streamShutdown();
		if (fInterrupt != NULL && fWorkLoop != NULL)
			fWorkLoop->removeEventSource(fInterrupt);
		OSSafeReleaseNULL(fInterrupt);
		OSSafeReleaseNULL(fWorkLoop);
		if (fChip != NULL) {
			fChip->detach();
			OSSafeReleaseNULL(fChip);
		}
		unmapResources();
		if (fIovaMap != NULL)
			IOFreeData(fIovaMap, (fIovaUnits + 7) / 8);
		fIovaMap = NULL;
		if (fReport != NULL)
			IOFreeData(fReport, kIrisReportBytes);
		fReport = NULL;
		if (fDeferred != NULL)
			IOFreeData(fDeferred, kIrisDeferBytes);
		fDeferred = NULL;
		IOLockUnlock(fHwLock);
	}
	IOService::stop(provider);
}

// also after a start() that failed, which stop() does not follow
void
PDQcomIris::free(void)
{
	if (fIdleCall != NULL)
		thread_call_free(fIdleCall);
	if (fReport != NULL)
		IOFreeData(fReport, kIrisReportBytes);
	if (fDeferred != NULL)
		IOFreeData(fDeferred, kIrisDeferBytes);
	fIdleCall = NULL;
	fReport = fDeferred = NULL;
	if (fHwLock != NULL)
		IOLockFree(fHwLock);
	if (fLock != NULL)
		IOLockFree(fLock);
	if (fReportLock != NULL)
		IOLockFree(fReportLock);
	fHwLock = fLock = fReportLock = NULL;
	IOService::free();
}

// one line to the kernel log and to the report
void
PDQcomIris::say(const char *fmt, ...)
{
	char line[1200];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (fDefer) {
		// memory only: no console, no lock
		uint32_t n = (uint32_t)strlen(line);

		if (fDeferredLen + n + 1 < kIrisDeferBytes) {
			memcpy(fDeferred + fDeferredLen, line, n + 1);
			fDeferredLen += n + 1;
		}
		return;
	}
	sayLine(line);
}

void
PDQcomIris::sayLine(const char *line, bool console)
{
	if (console)
		IOLog("PDQcomIris: %s\n", line);
	IOLockLock(fReportLock);
	uint32_t n = (uint32_t)strlen(line);
	if (fReportLen + n + 2 <= kIrisReportBytes) {
		memcpy(fReport + fReportLen, line, n);
		fReport[fReportLen + n] = '\n';
		fReport[fReportLen + n + 1] = 0;
		fReportLen += n + 1;
	}
	IOLockUnlock(fReportLock);
}

// on: say() stores its lines. off: the stored lines are logged, in order
void
PDQcomIris::deferSay(bool on)
{
	if (on) {
		fDeferredLen = 0;
		fDefer = fDeferred != NULL;
		return;
	}
	fDefer = false;
	for (uint32_t at = 0; at < fDeferredLen; at += (uint32_t)strlen(fDeferred + at) + 1)
		sayLine(fDeferred + at);
	fDeferredLen = 0;
}

int
PDQcomIris::copyReport(struct sysctl_req *req)
{
	// a copy, so the lock is not held across the copy-out to user space
	char *copy = (char *)IOMallocData(kIrisReportBytes);
	uint32_t len;
	int error;

	if (copy == NULL)
		return ENOMEM;
	IOLockLock(fReportLock);
	len = fReportLen;
	memcpy(copy, fReport, len);
	IOLockUnlock(fReportLock);
	copy[len] = 0;
	error = SYSCTL_OUT(req, copy, len + 1);
	IOFreeData(copy, kIrisReportBytes);
	return error;
}

IORegistryEntry *
irisFindNode(const char *want, uint32_t phandle)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *found = NULL, *e;
	size_t wl = want != NULL ? strlen(want) : 0;

	if (root == NULL)
		return NULL;
	OSIterator *it = IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively);
	while (it != NULL && found == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		if (want == NULL) {
			OSData *ph = OSDynamicCast(OSData, e->getProperty("phandle"));

			if (ph != NULL && ph->getLength() == 4 && *(const uint32_t *)ph->getBytesNoCopy() == phandle)
				found = e;
		} else {
			OSData *compat = OSDynamicCast(OSData, e->getProperty("compatible"));
			const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

			for (size_t o = 0; c != NULL && o < compat->getLength(); o += strnlen(c + o, compat->getLength() - o) + 1)
				if (strnlen(c + o, compat->getLength() - o) == wl && strncmp(c + o, want, wl) == 0) {
					found = e;
					break;
				}
		}
		if (found != NULL)
			found->retain();
	}
	OSSafeReleaseNULL(it);
	root->release();
	return found;
}

// The loader hands reg over in the kernel's byte order, two-cell fields as one 64-bit value
// (xnu-loader devtree-fdt.c)
bool
irisNodeReg(IORegistryEntry *e, uint64_t *base, uint64_t *size)
{
	OSData *reg = e != NULL ? OSDynamicCast(OSData, e->getProperty("reg")) : NULL;

	if (reg == NULL)
		return false;
	if (reg->getLength() >= 16) {
		const uint64_t *v = (const uint64_t *)reg->getBytesNoCopy();
		*base = v[0];
		*size = v[1];
		return true;
	}
	if (reg->getLength() == 8) {
		const uint32_t *v = (const uint32_t *)reg->getBytesNoCopy();
		*base = v[0];
		*size = v[1];
		return true;
	}
	return false;
}

IOMemoryMap *
irisMapPhys(uint64_t pa, uint64_t len)
{
	IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress((IOPhysicalAddress)pa, (IOByteCount)len, kIODirectionInOut);
	IOMemoryMap *map = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;

	OSSafeReleaseNULL(md);
	return map;
}

// the system SMMU the node's iommus entry names, and the codec's stream id and mask on it. Mapping
// reads no register
bool
PDQcomIris::mapSmmu(void)
{
	uint64_t base = 0, size = 0;

	if (fSmmu != NULL)
		return true;
	OSData *io = OSDynamicCast(OSData, fProvider->getProperty("iommus"));
	if (io == NULL || io->getLength() != 12) {
		say("the video-codec node has no iommus entry of three cells");
		return false;
	}
	const uint32_t *cells = (const uint32_t *)io->getBytesNoCopy();
	IORegistryEntry *smmu = irisFindNode(NULL, cells[0]);
	bool ok = irisNodeReg(smmu, &base, &size) && size >= 0x100000;
	OSSafeReleaseNULL(smmu);
	if (!ok) {
		say("the iommus entry does not name an SMMU with a 0x100000 register window");
		return false;
	}
	fStreamId = cells[1];
	fStreamMask = cells[2];
	if (fSmmuMap == NULL)
		fSmmuMap = irisMapPhys(base, 0x100000);
	if (fSmmuMap == NULL) {
		say("cannot map the SMMU");
		return false;
	}
	fSmmuPhys = base;
	fSmmu = (volatile uint8_t *)fSmmuMap->getVirtualAddress();
	return true;
}

void
PDQcomIris::unmapResources(void)
{
	fSmmu = NULL;
	OSSafeReleaseNULL(fSmmuMap);
}

// contiguous memory below 64 GB (the SMMU's 36-bit output, as sc8280xp_dpu.c sets it up), zeroed,
// with a write-combined view for the cpu: the codec does not see this cpu's cache
// (the same steps as pdos_malloc_contig_wc in fbsdkpi/xnu/pd_fbsd_os.cpp)
bool
PDQcomIris::allocBuf(IrisBuf *b, uint32_t size, uint32_t iova)
{
	uint32_t alloc = (size + 0xfff) & ~0xfffu;
	vm_size_t whole = round_page(alloc);

	bzero(b, sizeof(*b));
	b->bmd = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous, whole, 0x0000000fffffc000ULL);
	if (b->bmd == NULL)
		return false;
	if (b->bmd->prepare() != kIOReturnSuccess) {
		OSSafeReleaseNULL(b->bmd);
		return false;
	}
	b->phys = b->bmd->getPhysicalSegment(0, NULL, kIOMemoryMapperNone);
	bzero(b->bmd->getBytesNoCopy(), whole);
	b->bmd->performOperation(kIOMemoryIncoherentIOFlush, 0, whole);
	b->desc = IOMemoryDescriptor::withPhysicalAddress((IOPhysicalAddress)b->phys, whole, kIODirectionNone | kIOMemoryMapperNone);
	b->map = b->desc != NULL ? b->desc->map(kIOMapAnywhere | kIOMapWriteCombineCache) : NULL;
	if (b->map == NULL || b->phys == 0 || b->phys + whole > (1ull << 36)) {
		freeBuf(b);
		return false;
	}
	b->va = (volatile uint8_t *)b->map->getVirtualAddress();
	b->iova = iova;
	b->size = size;
	b->alloc = alloc;
	return true;
}

void
PDQcomIris::freeBuf(IrisBuf *b)
{
	OSSafeReleaseNULL(b->map);
	OSSafeReleaseNULL(b->desc);
	if (b->bmd != NULL) {
		b->bmd->complete();
		b->bmd->release();
	}
	bzero(b, sizeof(*b));
}

// spec 6.7 of the sc8280xp backend: what the report needs to show when the decoder fails, the
// backend's part and the SMMU's. Called before power goes
void
PDQcomIris::reportFailure(void)
{
	fChip->reportFailure();
	smmuLogFault();
}
