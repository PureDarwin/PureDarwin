/*
 * Copyright (c) 2022 Patrick Wildt <patrick@blueri.se>
 * SPDX-License-Identifier: ISC
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

// PDQcomSPMIArbiter.cpp - spmi pmic arbiter of the x1e80100
// The register layout and commands follow openbsd sys/dev/fdt/qcspmi.c (ISC).

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>

#include "PDQcomSPMI.h"

enum {
	kVersion = 0x00,
	kVersionV5 = 0x50000000,
	kVersionV7 = 0x70000000,
	kApidMapPpidShift = 8,
	kApidMapPpidMask = 0xfff,

	kCommand = 0x00,
	kOpExtWriteL = 0u << 27,
	kOpExtReadL = 1u << 27,
	kStatus = 0x08,
	kStatusDone = 1u << 0,
	kStatusFailure = 1u << 1,
	kStatusDenied = 1u << 2,
	kStatusDropped = 1u << 3,
	kWData0 = 0x10,
	kWData1 = 0x14,
	kRData0 = 0x18,
	kRData1 = 0x1c,

	kPpidValid = 1u << 15,
	kPpidMask = 0x7fff,
	kPollTries = 10000,
};

static const char *const kRegNames[] = { "core", "chnls", "obsrvr", "cnfg" };

static inline uint32_t
rd4(volatile uint8_t *base, uint32_t off)
{
	return *(volatile uint32_t *)(base + off);
}

static inline void
wr4(volatile uint8_t *base, uint32_t off, uint32_t val)
{
	*(volatile uint32_t *)(base + off) = val;
}

static int
regIndex(IORegistryEntry *e, const char *name)
{
	OSData *names = OSDynamicCast(OSData, e->getProperty("reg-names"));
	const char *c = names != NULL ? (const char *)names->getBytesNoCopy() : NULL;
	int i = 0;

	for (size_t off = 0; c != NULL && off < names->getLength(); off += strlen(c + off) + 1, i++) {
		if (strcmp(c + off, name) == 0)
			return i;
	}
	return -1;
}

// reg entries hold two address and two size cells
static bool
regEntry(IORegistryEntry *e, int idx, uint64_t *base, uint64_t *size)
{
	OSData *reg = OSDynamicCast(OSData, e->getProperty("reg"));
	const uint64_t *r;

	if (reg == NULL || idx < 0 || reg->getLength() < (size_t)(idx + 1) * 16)
		return false;
	r = (const uint64_t *)reg->getBytesNoCopy();
	*base = r[idx * 2];
	*size = r[idx * 2 + 1];
	return true;
}

bool
PDQcomSPMI::attachArbiter(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *arb = NULL, *bus = NULL, *e;
	OSIterator *it = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;
	uint32_t version;
	bool ok = false;

	while (it != NULL && arb == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		OSData *compat = OSDynamicCast(OSData, e->getProperty("compatible"));

		if (pdCompatHas(compat, "qcom,x1e80100-spmi-pmic-arb") || pdCompatHas(compat, "qcom,spmi-pmic-arb"))
			arb = e;
	}
	OSSafeReleaseNULL(it);
	if (arb == NULL) {
		IOLog("PDQcomSPMI: no arbiter in the device tree\n");
		goto out;
	}

	// the x1e80100 has one child node per bus, the driver uses the first
	it = arb->getChildIterator(gIODTPlane);
	while (it != NULL && bus == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		const char *name = e->getName(gIODTPlane);

		if (name != NULL && strncmp(name, "spmi", 4) == 0)
			bus = e;
	}
	OSSafeReleaseNULL(it);
	if (bus == NULL)
		bus = arb;

	for (unsigned i = 0; i < kRegCount; i++) {
		IORegistryEntry *node = i == kRegCnfg ? bus : arb;
		IOMemoryDescriptor *md;
		uint64_t base, size;

		if (!regEntry(node, regIndex(node, kRegNames[i]), &base, &size)) {
			IOLog("PDQcomSPMI: no %s registers\n", kRegNames[i]);
			goto out;
		}
		md = IOMemoryDescriptor::withPhysicalAddress(base, size, kIODirectionInOut);
		fMap[i] = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
		OSSafeReleaseNULL(md);
		if (fMap[i] == NULL) {
			IOLog("PDQcomSPMI: cannot map %s registers at 0x%llx\n", kRegNames[i], base);
			goto out;
		}
		fReg[i] = (volatile uint8_t *)fMap[i]->getVirtualAddress();
	}

	version = rd4(fReg[kRegCore], kVersion);
	if (version < kVersionV5) {
		IOLog("PDQcomSPMI: arbiter version 0x%08x is not supported\n", version);
		goto out;
	}
	if (version < kVersionV7) {
		fNumPeriph = 512;
		fChanStride = 0x10000;
		fObsvEeStride = 0x10000;
		fObsvApidStride = 0x80;
		fApidMap = 0x900;
		fOwnership = 0x700;
	} else {
		fNumPeriph = 1024;
		fChanStride = 0x1000;
		fObsvEeStride = 0x8000;
		fObsvApidStride = 0x20;
		fApidMap = 0x2000;
		fOwnership = 0x0;
	}

	{
		OSData *ee = OSDynamicCast(OSData, arb->getProperty("qcom,ee"));

		fEe = ee != NULL && ee->getLength() == 4 ? *(const uint32_t *)ee->getBytesNoCopy() : 0;
	}
	if (fEe > 5) {
		IOLog("PDQcomSPMI: execution environment %u is not supported\n", fEe);
		goto out;
	}

	for (uint32_t i = 0; i < fNumPeriph; i++) {
		uint32_t val = rd4(fReg[kRegCore], fApidMap + i * 4), ppid;

		if (val == 0)
			continue;
		ppid = (val >> kApidMapPpidShift) & kApidMapPpidMask;
		fWriteEe[i] = rd4(fReg[kRegCnfg], fOwnership + i * 4) & 0x7;
		if (!(fPpidToApid[ppid] & kPpidValid) || fWriteEe[i] == fEe)
			fPpidToApid[ppid] = kPpidValid | i;
	}
	IOLog("PDQcomSPMI: arbiter version 0x%08x, ee %u\n", version, fEe);
	ok = true;
out:
	OSSafeReleaseNULL(root);
	return ok;
}

IOReturn
PDQcomSPMI::read(uint8_t sid, uint16_t addr, void *buf, size_t len)
{
	uint16_t ppid = (uint16_t)((sid << 8) | (addr >> 8)), apid;
	uint8_t *out = (uint8_t *)buf;
	uint32_t off, reg = 0;
	IOReturn ret = kIOReturnTimeout;

	if (len == 0 || len > 8)
		return kIOReturnBadArgument;
	if (!(fPpidToApid[ppid] & kPpidValid))
		return kIOReturnNoDevice;
	apid = fPpidToApid[ppid] & kPpidMask;
	off = fObsvEeStride * fEe + fObsvApidStride * apid;

	IOLockLock(fLock);
	wr4(fReg[kRegObsrvr], off + kCommand, kOpExtReadL | ((addr & 0xff) << 4) | ((uint32_t)(len - 1) & 0x7));
	for (int i = 0; i < kPollTries; i++) {
		reg = rd4(fReg[kRegObsrvr], off + kStatus);
		if (reg & (kStatusFailure | kStatusDenied | kStatusDropped)) {
			ret = kIOReturnIOError;
			break;
		}
		if (reg & kStatusDone) {
			ret = kIOReturnSuccess;
			break;
		}
	}
	if (ret == kIOReturnSuccess) {
		uint32_t d[2] = { rd4(fReg[kRegObsrvr], off + kRData0), rd4(fReg[kRegObsrvr], off + kRData1) };

		memcpy(out, d, len);
	}
	IOLockUnlock(fLock);
	return ret;
}

IOReturn
PDQcomSPMI::write(uint8_t sid, uint16_t addr, const void *buf, size_t len)
{
	uint16_t ppid = (uint16_t)((sid << 8) | (addr >> 8)), apid;
	uint32_t off, reg = 0, d[2] = { 0, 0 };
	IOReturn ret = kIOReturnTimeout;

	if (len == 0 || len > 8)
		return kIOReturnBadArgument;
	if (!(fPpidToApid[ppid] & kPpidValid))
		return kIOReturnNoDevice;
	apid = fPpidToApid[ppid] & kPpidMask;
	if (fWriteEe[apid] != fEe)
		return kIOReturnNotPermitted;
	off = fChanStride * apid;
	memcpy(d, buf, len);

	IOLockLock(fLock);
	wr4(fReg[kRegChnls], off + kWData0, d[0]);
	if (len > 4)
		wr4(fReg[kRegChnls], off + kWData1, d[1]);
	wr4(fReg[kRegChnls], off + kCommand, kOpExtWriteL | ((addr & 0xff) << 4) | ((uint32_t)(len - 1) & 0x7));
	for (int i = 0; i < kPollTries; i++) {
		reg = rd4(fReg[kRegChnls], off + kStatus);
		if (reg & kStatusDone) {
			ret = reg & (kStatusFailure | kStatusDenied | kStatusDropped) ? kIOReturnIOError : kIOReturnSuccess;
			break;
		}
	}
	IOLockUnlock(fLock);
	return ret;
}
