/*
 * Copyright (c) 2023 Patrick Wildt <patrick@blueri.se>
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

// PDQcomSMEMService.cpp - qualcomm shared memory for the x1e80100
// The partition layout follows openbsd sys/dev/fdt/qcsmem.c (ISC) and the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>

#include "PDQcomSMEMService.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomSMEMService, IOService);

enum {
	kPage = 0x1000,
	kTocMagic = 0x434f5424,
	kTocVersion = 1,
	kTocHeaderSize = 0x20,
	kTocEntrySize = 0x30,
	kPartMagic = 0x54525024,
	kPartHeaderSize = 0x20,
	kItemHeaderSize = 0x10,
	kItemCanary = 0xa5a5,
	kHostGlobal = 0xfffe,
	kMaxItems = 512,
	kDefaultBase = 0xffe00000,
	kDefaultSize = 0x200000,
};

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

// first device tree node whose compatible list names want, retained
static IORegistryEntry *
findCompatible(const char *want)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *found = NULL, *e;
	OSIterator *it = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;

	while (it != NULL && found == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		if (compatHas(OSDynamicCast(OSData, e->getProperty("compatible")), want)) {
			found = e;
			found->retain();
		}
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(root);
	return found;
}

// the region the smem node's memory-region phandle names, the loader keeps cells as native u64
static bool
findRegion(uint64_t *pa, uint64_t *size)
{
	IORegistryEntry *smem = findCompatible("qcom,smem");
	IORegistryEntry *reserved = IORegistryEntry::fromPath("/reserved-memory", gIODTPlane);
	OSData *region = smem != NULL ? OSDynamicCast(OSData, smem->getProperty("memory-region")) : NULL;
	OSIterator *it = reserved != NULL && region != NULL && region->getLength() >= 4 ?
	    reserved->getChildIterator(gIODTPlane) : NULL;
	IORegistryEntry *e;
	bool found = false;

	while (it != NULL && !found && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		OSData *ph = OSDynamicCast(OSData, e->getProperty("AAPL,phandle"));
		OSData *reg = OSDynamicCast(OSData, e->getProperty("reg"));

		if (ph != NULL && ph->getLength() == 4 && reg != NULL && reg->getLength() >= 16 &&
		    *(const uint32_t *)ph->getBytesNoCopy() == *(const uint32_t *)region->getBytesNoCopy()) {
			*pa = ((const uint64_t *)reg->getBytesNoCopy())[0];
			*size = ((const uint64_t *)reg->getBytesNoCopy())[1];
			found = true;
		}
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(reserved);
	OSSafeReleaseNULL(smem);
	return found;
}

PDQcomSMEMService *
PDQcomSMEMService::copy(uint64_t timeoutNs)
{
	OSDictionary *match = IOService::serviceMatching("PDQcomSMEMService");
	IOService *svc = match != NULL ? IOService::waitForMatchingService(match, timeoutNs) : NULL;
	PDQcomSMEMService *smem = OSDynamicCast(PDQcomSMEMService, svc);

	OSSafeReleaseNULL(match);
	if (smem == NULL)
		OSSafeReleaseNULL(svc);
	return smem;
}

void
PDQcomSMEMService::allow(uint32_t offset, uint32_t size)
{
	for (uint32_t p = offset / kPage; p < (offset + size + kPage - 1) / kPage && p < fSize / kPage; p++)
		fReadable[p / 8] |= 1 << (p % 8);
}

bool
PDQcomSMEMService::readable(uint32_t offset, uint32_t size) const
{
	if (fBase == NULL || size == 0 || offset >= fSize || size > fSize - offset)
		return false;
	for (uint32_t p = offset / kPage; p <= (offset + size - 1) / kPage; p++) {
		if (!(fReadable[p / 8] & (1 << (p % 8))))
			return false;
	}
	return true;
}

uint16_t
PDQcomSMEMService::rd16(uint32_t offset) const
{
	return readable(offset, 2) ? *(volatile uint16_t *)(fBase + offset) : 0;
}

uint32_t
PDQcomSMEMService::rd32(uint32_t offset) const
{
	return readable(offset, 4) ? *(volatile uint32_t *)(fBase + offset) : 0;
}

// a partition of the apps host with host1, or the global one. The header must agree with the table
bool
PDQcomSMEMService::addPartition(uint32_t offset, uint32_t size, uint32_t cacheline, uint16_t host0,
    uint16_t host1, uint32_t index)
{
	bool global = host0 == kHostGlobal && host1 == kHostGlobal;
	uint16_t peer = host0 == kPDQcomSMEMHostApps ? host1 : host0;
	Partition *part = global ? &fGlobal : (peer < kPDQcomSMEMHostCount ? &fHosts[peer] : NULL);
	uint32_t uncached, cached;

	if (part == NULL || part->valid || (!global && host0 == host1) || offset % kPage != 0 ||
	    size < kPartHeaderSize || offset >= fSize || size > fSize - offset)
		return false;
	allow(offset, kPage);
	if (rd32(offset) != kPartMagic || rd16(offset + 4) != host0 || rd16(offset + 6) != host1 ||
	    rd32(offset + 8) != size) {
		IOLog("PDQcomSMEM: partition %u header does not match the table\n", index);
		return false;
	}
	uncached = rd32(offset + 12);
	cached = rd32(offset + 16);
	if (uncached > size || cached > size || uncached > cached) {
		IOLog("PDQcomSMEM: partition %u has bad free offsets 0x%x 0x%x\n", index, uncached, cached);
		return false;
	}
	allow(offset, size);
	part->offset = offset;
	part->size = size;
	part->cacheline = cacheline != 0 ? cacheline : 8;
	part->valid = true;
	IOLog("PDQcomSMEM: partition hosts 0x%x 0x%x at 0x%x, size 0x%x, free uncached 0x%x cached 0x%x\n",
	    host0, host1, offset, size, uncached, cached);
	return true;
}

// the table of contents is in the last page of the region
bool
PDQcomSMEMService::readTable(void)
{
	uint32_t toc = fSize - kPage, count;

	allow(toc, kPage);
	if (rd32(toc) != kTocMagic || rd32(toc + 4) != kTocVersion) {
		IOLog("PDQcomSMEM: unsupported table 0x%x version %u\n", rd32(toc), rd32(toc + 4));
		return false;
	}
	count = rd32(toc + 8);
	if (count > (kPage - kTocHeaderSize) / kTocEntrySize)
		count = (kPage - kTocHeaderSize) / kTocEntrySize;
	IOLog("PDQcomSMEM: table of contents version %u, %u entries\n", rd32(toc + 4), count);

	for (uint32_t i = 0; i < count; i++) {
		uint32_t e = toc + kTocHeaderSize + i * kTocEntrySize;
		uint32_t offset = rd32(e), size = rd32(e + 4), cacheline = rd32(e + 16);
		uint16_t host0 = rd16(e + 12), host1 = rd16(e + 14);

		IOLog("PDQcomSMEM: toc %u: offset 0x%x, size 0x%x, flags 0x%x, hosts 0x%x 0x%x, cacheline %u\n", i,
		    offset, size, rd32(e + 8), host0, host1, cacheline);
		// partitions of other hosts are never touched
		if (offset == 0 || size == 0 || offset == toc)
			continue;
		if (host0 == kPDQcomSMEMHostApps || host1 == kPDQcomSMEMHostApps ||
		    (host0 == kHostGlobal && host1 == kHostGlobal))
			addPartition(offset, size, cacheline, host0, host1, i);
	}
	return fGlobal.valid || fHosts[kPDQcomSMEMHostAdsp].valid;
}

// the uncached items first, then the cached ones from the end of the partition
bool
PDQcomSMEMService::find(const Partition &part, uint32_t item, uint32_t *offset, uint32_t *size) const
{
	uint32_t uncached = rd32(part.offset + 12), cached = rd32(part.offset + 16);
	uint32_t entry = part.offset + kPartHeaderSize, last = part.offset + uncached;
	uint32_t step = (kItemHeaderSize + part.cacheline - 1) / part.cacheline * part.cacheline;

	while (entry + kItemHeaderSize <= last) {
		uint32_t len = rd32(entry + 4), padData = rd16(entry + 8), padHdr = rd16(entry + 10);

		if (rd16(entry) != kItemCanary || len > part.size || padData > len)
			return false;
		if (rd16(entry + 2) == item) {
			*offset = entry + kItemHeaderSize + padHdr;
			*size = len - padData;
			return *offset + len <= part.offset + part.size;
		}
		entry += kItemHeaderSize + padHdr + len;
	}

	if (step > part.size || cached > part.size)
		return false;
	entry = part.offset + part.size - step;
	last = part.offset + cached;
	while (entry > last) {
		uint32_t len = rd32(entry + 4), padData = rd16(entry + 8);

		if (rd16(entry) != kItemCanary || len > part.size || padData > len || len + step > entry - part.offset)
			return false;
		if (rd16(entry + 2) == item) {
			*offset = entry - len;
			*size = len - padData;
			return true;
		}
		entry -= len + step;
	}
	return false;
}

void
PDQcomSMEMService::logItems(const Partition &part, uint32_t host) const
{
	uint32_t entry = part.offset + kPartHeaderSize, last = part.offset + rd32(part.offset + 12);

	for (unsigned n = 0; n < kMaxItems && entry + kItemHeaderSize <= last; n++) {
		uint32_t len = rd32(entry + 4), padData = rd16(entry + 8), padHdr = rd16(entry + 10);

		if (rd16(entry) != kItemCanary || len > part.size || padData > len) {
			IOLog("PDQcomSMEM: host %u: bad item header at 0x%x\n", host, entry);
			return;
		}
		IOLog("PDQcomSMEM: host %u item 0x%x size 0x%x\n", host, rd16(entry + 2), len - padData);
		entry += kItemHeaderSize + padHdr + len;
	}
}

void *
PDQcomSMEMService::getItem(uint32_t host, uint32_t item, uint32_t *size)
{
	const Partition *parts[2] = { host < kPDQcomSMEMHostCount ? &fHosts[host] : NULL, &fGlobal };
	uint32_t offset, len;

	for (unsigned i = 0; i < 2; i++) {
		if (parts[i] != NULL && parts[i]->valid && find(*parts[i], item, &offset, &len)) {
			if (size != NULL)
				*size = len;
			return (void *)(fBase + offset);
		}
	}
	return NULL;
}

bool
PDQcomSMEMService::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	// the platform expert can replace the root compatible, the board's own list stays in pd,board-compatible
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	uint64_t pa = kDefaultBase, size = kDefaultSize;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;

	if (!findRegion(&pa, &size)) {
		pa = kDefaultBase;
		size = kDefaultSize;
		IOLog("PDQcomSMEM: no region in the device tree, using 0x%llx\n", pa);
	}
	if (size < 2 * kPage || size > 0x10000000 || (size & (kPage - 1)) != 0 || size / kPage > sizeof(fReadable) * 8)
		return false;

	IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(pa, size, kIODirectionInOut);
	fMap = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
	OSSafeReleaseNULL(md);
	if (fMap == NULL)
		return false;
	fBase = (volatile uint8_t *)fMap->getVirtualAddress();
	fPhys = pa;
	fSize = (uint32_t)size;
	IOLog("PDQcomSMEM: region 0x%llx, size 0x%x\n", pa, fSize);

	if (!readTable())
		return false;
	if (fHosts[kPDQcomSMEMHostAdsp].valid)
		logItems(fHosts[kPDQcomSMEMHostAdsp], kPDQcomSMEMHostAdsp);

	registerService();
	return true;
}

void
PDQcomSMEMService::free(void)
{
	OSSafeReleaseNULL(fMap);
	super::free();
}
