// PDQcomSCM.cpp - qualcomm secure monitor calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The call layout follows openbsd sys/dev/fdt/qcscm.c (ISC) and the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>

#include "PDQcomSCM.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomSCM, IOService);

enum {
	kOwnerSip = 2,
	kSvcPas = 0x02,
	kSvcInfo = 0x06,
	kSvcMemProt = 0x0c,
	kPasInitImage = 0x01,
	kPasMemSetup = 0x02,
	kPasAuthAndReset = 0x05,
	kInfoCallAvailable = 0x01,
	kInfoVersion = 0x03,
	kMemProtAssign = 0x16,
	kMemProtBridgeEnable = 0x1c,
	kMemProtBridgeDelete = 0x1d,
	kMemProtBridgeCreate = 0x1e,
	kInterrupted = 1,
	kMaxResumes = 100000,
};

static void
smc(const uint64_t in[8], uint64_t out[8])
{
	register uint64_t x0 __asm__("x0") = in[0];
	register uint64_t x1 __asm__("x1") = in[1];
	register uint64_t x2 __asm__("x2") = in[2];
	register uint64_t x3 __asm__("x3") = in[3];
	register uint64_t x4 __asm__("x4") = in[4];
	register uint64_t x5 __asm__("x5") = in[5];
	register uint64_t x6 __asm__("x6") = in[6];
	register uint64_t x7 __asm__("x7") = in[7];

	__asm__ volatile ("smc #0"
	    : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
	    : : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
	out[0] = x0;
	out[1] = x1;
	out[2] = x2;
	out[3] = x3;
	out[4] = x4;
	out[5] = x5;
	out[6] = x6;
	out[7] = x7;
}

static bool
compatHas(OSData *compat, const char *want)
{
	const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

	for (size_t off = 0; c != NULL && off < compat->getLength(); off += strlen(c + off) + 1) {
		if (strcmp(c + off, want) == 0)
			return true;
	}
	return false;
}

static void
cleanRange(const void *va, size_t size)
{
	uintptr_t p = (uintptr_t)va & ~(uintptr_t)63, end = (uintptr_t)va + size;

	for (; p < end; p += 64)
		__asm__ volatile ("dc cvac, %0" : : "r"(p) : "memory");
	__asm__ volatile ("dsb sy" ::: "memory");
}

PDQcomSCM *
PDQcomSCM::copy(uint64_t timeoutNs)
{
	OSDictionary *match = IOService::serviceMatching("PDQcomSCM");
	IOService *svc = match != NULL ? IOService::waitForMatchingService(match, timeoutNs) : NULL;
	PDQcomSCM *scm = OSDynamicCast(PDQcomSCM, svc);

	OSSafeReleaseNULL(match);
	if (scm == NULL)
		OSSafeReleaseNULL(svc);
	return scm;
}

int64_t
PDQcomSCM::call(uint32_t fid, uint32_t arginfo, const uint64_t *args, unsigned nargs, uint64_t *res)
{
	uint64_t in[8] = { fid, arginfo }, out[8];
	unsigned resumes = 0;

	if (nargs > kPDQcomSCMMaxArgs || (nargs != 0 && args == NULL))
		return kPDQcomSCMBadArgs;

	IOLockLock(fLock);
	if (nargs > 4 && fExtra == NULL) {
		IOLockUnlock(fLock);
		return kPDQcomSCMNoMemory;
	}
	for (unsigned i = 0; i < nargs && i < 4; i++)
		in[2 + i] = args[i];
	if (nargs > 4) {
		uint64_t *extra = (uint64_t *)fExtra->getBytesNoCopy();

		// the fourth register argument is replaced by the address of arguments 3 and up
		for (unsigned i = 3; i < nargs; i++)
			extra[i - 3] = args[i];
		cleanRange(extra, (nargs - 3) * sizeof(uint64_t));
		in[5] = fExtraPhys;
	}

	for (;;) {
		smc(in, out);
		if (out[0] != kInterrupted)
			break;
		if (++resumes >= kMaxResumes) {
			out[0] = (uint64_t)(int64_t)kPDQcomSCMBusy;
			break;
		}
		in[0] = kInterrupted;
		in[6] = out[6];
	}
	fResumes = resumes;
	IOLockUnlock(fLock);

	if (res != NULL) {
		res[0] = out[1];
		res[1] = out[2];
		res[2] = out[3];
	}
	return (int64_t)out[0];
}

bool
PDQcomSCM::callAvailable(uint32_t fid)
{
	uint64_t arg = fid & 0x3fffffff, res[3];

	return call(PDQcomSCM::fid(kOwnerSip, kSvcInfo, kInfoCallAvailable), argInfo(1), &arg, 1, res) == 0 &&
	    res[0] == 1;
}

// a failed call returns its status, else the result word the secure world gave
static int
statusOrResult(int64_t status, const uint64_t *res)
{
	return status != 0 ? (int)status : (int)res[0];
}

int
PDQcomSCM::pasInitImage(uint32_t pas, uint64_t metadataPhys)
{
	uint64_t args[2] = { pas, metadataPhys }, res[3];
	int64_t r = call(fid(kOwnerSip, kSvcPas, kPasInitImage), argInfo(2) | argType(1, kPDQcomSCMArgRW), args, 2, res);

	return statusOrResult(r, res);
}

int
PDQcomSCM::pasMemSetup(uint32_t pas, uint64_t phys, uint64_t size)
{
	uint64_t args[3] = { pas, phys, size }, res[3];
	int64_t r = call(fid(kOwnerSip, kSvcPas, kPasMemSetup), argInfo(3), args, 3, res);

	return statusOrResult(r, res);
}

int
PDQcomSCM::pasAuthAndReset(uint32_t pas)
{
	uint64_t args[1] = { pas }, res[3];
	int64_t r = call(fid(kOwnerSip, kSvcPas, kPasAuthAndReset), argInfo(1), args, 1, res);

	return statusOrResult(r, res);
}

int64_t
PDQcomSCM::hypAssign(const uint64_t *args, unsigned nargs, uint32_t arginfo, uint64_t *res)
{
	return call(fid(kOwnerSip, kSvcMemProt, kMemProtAssign), arginfo, args, nargs, res);
}

int
PDQcomSCM::shmBridgeEnable(void)
{
	uint64_t res[3];

	return (int)call(fid(kOwnerSip, kSvcMemProt, kMemProtBridgeEnable), 0, NULL, 0, res);
}

int
PDQcomSCM::shmBridgeCreate(const uint64_t args[4], uint64_t *handle)
{
	uint64_t res[3];
	int64_t r = call(fid(kOwnerSip, kSvcMemProt, kMemProtBridgeCreate), argInfo(4), args, 4, res);

	if (r == 0 && handle != NULL)
		*handle = res[0];
	return (int)r;
}

int
PDQcomSCM::shmBridgeDelete(uint64_t handle)
{
	uint64_t res[3];

	return (int)call(fid(kOwnerSip, kSvcMemProt, kMemProtBridgeDelete), argInfo(1), &handle, 1, res);
}

bool
PDQcomSCM::start(IOService *provider)
{
	IORegistryEntry *node = IORegistryEntry::fromPath("/firmware/scm", gIODTPlane);
	bool x1e = node != NULL && compatHas(OSDynamicCast(OSData, node->getProperty("compatible")), "qcom,scm-x1e80100");
	uint64_t arg, res[3];
	uint32_t probe = fid(kOwnerSip, kSvcInfo, kInfoVersion);
	int64_t r;

	OSSafeReleaseNULL(node);
	if (!x1e || !super::start(provider))
		return false;

	fLock = IOLockAlloc();
	if (fLock == NULL)
		return false;
	fExtra = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, kIODirectionInOut, 0x1000, 0xfffff000ULL);
	if (fExtra != NULL) {
		addr64_t pa = fExtra->getPhysicalSegment(0, NULL, kIOMemoryMapperNone);

		bzero(fExtra->getBytesNoCopy(), 0x1000);
		fExtraPhys = pa;
	} else {
		IOLog("PDQcomSCM: no page for extra arguments\n");
	}

	IOLog("PDQcomSCM: call 0x%x available: %s\n", probe, callAvailable(probe) ? "yes" : "no");
	arg = 0xa;
	r = call(probe, argInfo(1), &arg, 1, res);
	IOLog("PDQcomSCM: call 0x%x {0xa}: status %lld, res 0x%llx 0x%llx 0x%llx, %u resumes\n", probe, r,
	    res[0], res[1], res[2], fResumes);

	registerService();
	return true;
}

void
PDQcomSCM::free(void)
{
	OSSafeReleaseNULL(fExtra);
	if (fLock != NULL)
		IOLockFree(fLock);
	super::free();
}
