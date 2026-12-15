// PDQcomPAS.cpp - boot the adsp of the x1e80100 through the peripheral authentication service
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The boot order follows openbsd sys/dev/fdt/qcpas.c, qcaoss.c and qcipcc.c (ISC) and the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <pexpert/pexpert.h>

extern "C" {
int IODTGetLoaderInfo(const char *key, void **infoAddr, int *infoSize);
void IODTFreeLoaderInfo(const char *key, void *infoAddr, int infoSize);
vm_offset_t ml_static_ptovirt(vm_offset_t paddr);
void ml_psci_idle_hold(boolean_t hold);
}

#include "PDQcomPAS.h"
#include "PDQcomSCM.h"
#include "PDQcomSMEMService.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomPAS, IOService);

enum {
	kPasAdsp = 0x01,
	kPasAdspDtb = 0x24,
	kPasAdspLite = 0x1f,
	kPasShutdown = 0x06,

	kMainBase = 0x87e00000,
	kMainSize = 0x3a00000,
	kDtbBase = 0x8b800000,
	kDtbSize = 0x80000,

	kAossBase = 0xc300000,
	kAossSize = 0x400,
	kIpccBase = 0x408000,
	kIpccSize = 0x1000,
	kIpccSendId = 0x0c,
	kAossClient = 0,
	kAossSignal = 0,

	kAossMagic = 0x4d41494c,
	kAossVersion = 1,
	kAossStateUp = 0xffff,
	kAossLinkState = 0x24,
	kAossLinkStateAck = 0x28,
	kAossChState = 0x2c,
	kAossChStateAck = 0x30,
	kAossUcoreLinkState = 0x0c,
	kAossUcoreLinkStateAck = 0x10,
	kAossUcoreChState = 0x14,
	kAossUcoreChStateAck = 0x18,
	kAossMboxSize = 0x34,
	kAossMboxOffset = 0x38,
	kAossMsgSize = 64,

	kSmp2pRemoteItem = 0x1bb,
	kSmp2pWords = 0x154 / 4,

	kElfHeaderSize = 52,
	kPhdrSize = 32,
	kPtLoad = 1,
	kMdtTypeMask = 7 << 24,
	kMdtTypeHash = 2 << 24,
	kMdtRelocatable = 1 << 27,
	kFwLimit = 48 * 1024 * 1024,
	kPage = 0x1000,
};

struct Region {
	uint64_t pa;
	uint64_t size;
	IOMemoryMap *map;
};

struct Image {
	const char *name;
	uint32_t pas;
	uint8_t *fw;
	uint32_t fwLen;
	IOBufferMemoryDescriptor *meta;
	uint64_t metaPhys;
	uint64_t minpa, maxpa;
	bool relocate;
	uint32_t phnum;
	uint32_t hashseg;
};

static const char kDefaultMain[] = "qcom/x1e80100/LENOVO/83ED/qcadsp8380.mbn";
static const char kDefaultDtb[] = "qcom/x1e80100/LENOVO/83ED/adsp_dtbs.elf";

static const char kReadyResource[] = "PDQcomADSP";
static const char kRunningResource[] = "PDQcomADSPRunning";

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

// the reserved region that entry idx of the node's memory-region names, cells are native u64
static bool
findRegion(IORegistryEntry *node, unsigned idx, uint64_t *pa, uint64_t *size)
{
	IORegistryEntry *reserved = IORegistryEntry::fromPath("/reserved-memory", gIODTPlane);
	OSData *region = node != NULL ? OSDynamicCast(OSData, node->getProperty("memory-region")) : NULL;
	OSIterator *it = reserved != NULL && region != NULL && region->getLength() >= 4 * (idx + 1) ?
	    reserved->getChildIterator(gIODTPlane) : NULL;
	IORegistryEntry *e;
	bool found = false;

	while (it != NULL && !found && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		OSData *ph = OSDynamicCast(OSData, e->getProperty("AAPL,phandle"));
		OSData *reg = OSDynamicCast(OSData, e->getProperty("reg"));

		if (ph != NULL && ph->getLength() == 4 && reg != NULL && reg->getLength() >= 16 &&
		    *(const uint32_t *)ph->getBytesNoCopy() == ((const uint32_t *)region->getBytesNoCopy())[idx]) {
			*pa = ((const uint64_t *)reg->getBytesNoCopy())[0];
			*size = ((const uint64_t *)reg->getBytesNoCopy())[1];
			found = true;
		}
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(reserved);
	return found;
}

// the carve-out from the device tree, which must agree with the known layout, else the known one
static bool
pickRegion(IORegistryEntry *node, unsigned idx, uint64_t base, uint64_t size, const char *what, Region *out)
{
	uint64_t pa, len;

	out->pa = base;
	out->size = size;
	if (findRegion(node, idx, &pa, &len)) {
		if (pa != base || len < size) {
			IOLog("PDQcomPAS: %s region 0x%llx size 0x%llx in the device tree is not the known one\n", what, pa, len);
			return false;
		}
		out->size = len;
		IOLog("PDQcomPAS: %s region 0x%llx size 0x%llx from the device tree\n", what, pa, len);
	} else {
		IOLog("PDQcomPAS: %s region 0x%llx size 0x%llx, fixed values\n", what, base, size);
	}
	return true;
}

static bool
mapRegion(Region *r)
{
	IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(r->pa, r->size, kIODirectionInOut);

	r->map = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
	OSSafeReleaseNULL(md);
	return r->map != NULL;
}

static void
cleanRange(const void *va, size_t size)
{
	uintptr_t p = (uintptr_t)va & ~(uintptr_t)63, end = (uintptr_t)va + size;

	for (; p < end; p += 64)
		__asm__ volatile ("dc cvac, %0" : : "r"(p) : "memory");
	__asm__ volatile ("dsb sy" ::: "memory");
}

// device memory takes only aligned accesses
static void
devWrite(volatile uint8_t *dst, const uint8_t *src, size_t n)
{
	while (n > 0 && ((uintptr_t)dst & 7) != 0) {
		*dst++ = src != NULL ? *src++ : 0;
		n--;
	}
	for (; n >= 8; n -= 8, dst += 8) {
		uint64_t v = 0;

		if (src != NULL) {
			memcpy(&v, src, 8);
			src += 8;
		}
		*(volatile uint64_t *)dst = v;
	}
	while (n-- > 0)
		*dst++ = src != NULL ? *src++ : 0;
}

static uint32_t
le32(const uint8_t *p)
{
	uint32_t v;

	memcpy(&v, p, 4);
	return v;
}

static const char *
baseName(const char *path)
{
	const char *base = path;

	for (; *path != 0; path++) {
		if (*path == '/')
			base = path + 1;
	}
	return base;
}

// the loader keeps a file in memory and names it in /chosen/memory-map as Firmware-<file>, like RAMDisk
static bool
loaderFile(const char *name, uint8_t **data, uint32_t *size)
{
	char key[160];
	void *paddr = NULL;
	int len = 0;
	vm_offset_t va;
	uint8_t *buf;

	snprintf(key, sizeof(key), "Firmware-%s", baseName(name));
	if (IODTGetLoaderInfo(key, &paddr, &len) != 0)
		return false;
	// the loader's pages are in the kernel's static map, so no descriptor is needed
	va = (len > 0 && (uint64_t)len <= kFwLimit) ? ml_static_ptovirt((vm_offset_t)paddr) : 0;
	buf = va != 0 ? (uint8_t *)IOMallocData((vm_size_t)len) : NULL;
	if (buf == NULL) {
		IOLog("PDQcomPAS: %s at %p size %d cannot be read\n", key, paddr, len);
		return false;
	}
	memcpy(buf, (const void *)va, (size_t)len);
	*data = buf;
	*size = (uint32_t)len;
	IOLog("PDQcomPAS: %s from the loader, %d bytes at %p\n", key, len, paddr);
	// the copy is ours now, the loader's pages go back to the vm
	IODTFreeLoaderInfo(key, paddr, len);
	return true;
}

static bool
loaderHas(const char *name)
{
	char key[160];
	IORegistryEntry *map = IORegistryEntry::fromPath("/chosen/memory-map", gIODTPlane);
	bool has;

	snprintf(key, sizeof(key), "Firmware-%s", baseName(name));
	has = map != NULL && map->getProperty(key) != NULL;
	OSSafeReleaseNULL(map);
	return has;
}

static bool
loadFirmware(const char *name, uint8_t **data, uint32_t *size)
{
	return loaderFile(name, data, size);
}

static bool
phdrAt(const Image *img, uint32_t i, uint32_t f[8])
{
	const uint8_t *p = img->fw + kElfHeaderSize + i * kPhdrSize;

	if (kElfHeaderSize + (uint64_t)(i + 1) * kPhdrSize > img->fwLen)
		return false;
	for (unsigned k = 0; k < 8; k++)
		f[k] = le32(p + 4 * k);
	return true;
}

// field indexes of a program header
enum { kType, kOffset, kVaddr, kPaddr, kFilesz, kMemsz, kFlags };

// finds the load range and the hash segment, then keeps the metadata in a contiguous buffer
static bool
prepareImage(Image *img)
{
	const uint8_t *fw = img->fw;
	uint32_t p0[8], ph[8], f[8];
	uint64_t metaLen, seglen = 0;

	if (img->fwLen < kElfHeaderSize + 2 * kPhdrSize || memcmp(fw, "\177ELF", 4) != 0 || fw[4] != 1) {
		IOLog("PDQcomPAS: %s is not an elf32 image\n", img->name);
		return false;
	}
	img->phnum = (uint32_t)fw[44] | (uint32_t)fw[45] << 8;
	if (img->phnum < 2 || !phdrAt(img, 0, p0) || p0[kType] == kPtLoad) {
		IOLog("PDQcomPAS: %s has no metadata segment\n", img->name);
		return false;
	}

	img->minpa = ~(uint64_t)0;
	img->maxpa = 0;
	for (uint32_t i = 0; i < img->phnum; i++) {
		if (!phdrAt(img, i, f))
			return false;
		if ((f[kFlags] & kMdtTypeMask) == kMdtTypeHash) {
			if (i > 0 && img->hashseg == 0)
				img->hashseg = i;
			continue;
		}
		if (f[kType] != kPtLoad || f[kMemsz] == 0)
			continue;
		if (f[kFlags] & kMdtRelocatable)
			img->relocate = true;
		if (f[kPaddr] < img->minpa)
			img->minpa = f[kPaddr];
		if ((uint64_t)f[kPaddr] + f[kMemsz] > img->maxpa)
			img->maxpa = ((uint64_t)f[kPaddr] + f[kMemsz] + kPage - 1) & ~(uint64_t)(kPage - 1);
	}
	if (img->hashseg == 0 || img->maxpa <= img->minpa || !phdrAt(img, img->hashseg, ph)) {
		IOLog("PDQcomPAS: %s has no hash segment or no load segment\n", img->name);
		return false;
	}

	metaLen = (uint64_t)p0[kFilesz] + ph[kFilesz];
	if (p0[kFilesz] > img->fwLen || (uint64_t)ph[kOffset] + ph[kFilesz] > img->fwLen || metaLen == 0) {
		IOLog("PDQcomPAS: %s metadata does not fit the file\n", img->name);
		return false;
	}
	img->meta = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous, (metaLen + kPage - 1) & ~(uint64_t)(kPage - 1),
	    0x0000fffffffff000ULL);
	if (img->meta == NULL || img->meta->prepare() != kIOReturnSuccess) {
		IOLog("PDQcomPAS: %s: no contiguous buffer for the metadata\n", img->name);
		OSSafeReleaseNULL(img->meta);
		return false;
	}
	img->metaPhys = img->meta->getPhysicalSegment(0, &seglen, kIOMemoryMapperNone);
	if (img->metaPhys == 0 || seglen < metaLen) {
		IOLog("PDQcomPAS: %s: metadata buffer is not contiguous\n", img->name);
		return false;
	}
	bzero(img->meta->getBytesNoCopy(), img->meta->getLength());
	memcpy(img->meta->getBytesNoCopy(), fw, p0[kFilesz]);
	memcpy((uint8_t *)img->meta->getBytesNoCopy() + p0[kFilesz], fw + ph[kOffset], ph[kFilesz]);
	cleanRange(img->meta->getBytesNoCopy(), img->meta->getLength());
	IOLog("PDQcomPAS: %s: %u headers, metadata %llu bytes at 0x%llx, load range 0x%llx to 0x%llx%s\n", img->name,
	    img->phnum, metaLen, img->metaPhys, img->minpa, img->maxpa, img->relocate ? ", relocatable" : "");
	return true;
}

// the segments go to the carve-out, relative to its base or to the lowest address when relocatable
static bool
loadSegments(const Image *img, const Region *r)
{
	volatile uint8_t *base = (volatile uint8_t *)r->map->getVirtualAddress();
	uint64_t reloc = img->relocate ? img->minpa : r->pa;
	uint32_t f[8];

	for (uint32_t i = 0; i < img->phnum; i++) {
		if (!phdrAt(img, i, f))
			return false;
		if ((f[kFlags] & kMdtTypeMask) == kMdtTypeHash || f[kType] != kPtLoad || f[kMemsz] == 0)
			continue;
		if (f[kPaddr] < reloc || f[kPaddr] - reloc + f[kMemsz] > r->size || f[kFilesz] > f[kMemsz]) {
			IOLog("PDQcomPAS: %s: segment %u does not fit the carve-out\n", img->name, i);
			return false;
		}
		if (f[kFilesz] != 0 && (uint64_t)f[kOffset] + f[kFilesz] > img->fwLen) {
			IOLog("PDQcomPAS: %s: segment %u is outside the file\n", img->name, i);
			return false;
		}
		devWrite(base + (f[kPaddr] - reloc), f[kFilesz] != 0 ? img->fw + f[kOffset] : NULL, f[kFilesz]);
		devWrite(base + (f[kPaddr] - reloc) + f[kFilesz], NULL, f[kMemsz] - f[kFilesz]);
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	return true;
}

static bool
loadImage(PDQcomSCM *scm, Image *img, Region *r)
{
	int rc;

	rc = scm->pasInitImage(img->pas, img->metaPhys);
	IOLog("PDQcomPAS: init_image pas 0x%x meta 0x%llx: status %d\n", img->pas, img->metaPhys, rc);
	if (rc != 0)
		return false;
	rc = scm->pasMemSetup(img->pas, r->pa, img->maxpa - img->minpa);
	IOLog("PDQcomPAS: mem_setup pas 0x%x base 0x%llx size 0x%llx: status %d\n", img->pas, r->pa,
	    img->maxpa - img->minpa, rc);
	if (rc != 0)
		return false;
	if (!loadSegments(img, r))
		return false;
	IOLog("PDQcomPAS: pas 0x%x segments are in the carve-out\n", img->pas);
	rc = scm->pasAuthAndReset(img->pas);
	IOLog("PDQcomPAS: auth_and_reset pas 0x%x: status %d\n", img->pas, rc);
	return rc == 0;
}

static inline uint32_t
rd(volatile uint8_t *b, uint32_t off)
{
	return *(volatile uint32_t *)(b + off);
}

static inline void
wr(volatile uint8_t *b, uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(b + off) = v;
}

static bool
waitFor(volatile uint8_t *b, uint32_t off, uint32_t want)
{
	for (int i = 0; i < 1000; i++) {
		if (rd(b, off) == want)
			return true;
		IOSleep(1);
	}
	return false;
}

// the qmp link to the always on processor, then the message that tells it the adsp image is loaded
static bool
aossLoadState(void)
{
	IOMemoryDescriptor *aossMd = IOMemoryDescriptor::withPhysicalAddress(kAossBase, kAossSize, kIODirectionInOut);
	IOMemoryDescriptor *ipccMd = IOMemoryDescriptor::withPhysicalAddress(kIpccBase, kIpccSize, kIODirectionInOut);
	IOMemoryMap *aossMap = aossMd != NULL ? aossMd->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
	IOMemoryMap *ipccMap = ipccMd != NULL ? ipccMd->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
	volatile uint8_t *aoss = aossMap != NULL ? (volatile uint8_t *)aossMap->getVirtualAddress() : NULL;
	volatile uint8_t *ipcc = ipccMap != NULL ? (volatile uint8_t *)ipccMap->getVirtualAddress() : NULL;
	uint32_t offset, size;
	char msg[kAossMsgSize];
	bool ok = false;

	OSSafeReleaseNULL(aossMd);
	OSSafeReleaseNULL(ipccMd);
	if (aoss == NULL || ipcc == NULL) {
		IOLog("PDQcomPAS: aoss: cannot map the qmp or ipcc registers\n");
		goto out;
	}
	if (rd(aoss, 0) != kAossMagic || rd(aoss, 4) != kAossVersion) {
		IOLog("PDQcomPAS: aoss: invalid qmp info 0x%x version %u\n", rd(aoss, 0), rd(aoss, 4));
		goto out;
	}
	offset = rd(aoss, kAossMboxOffset);
	size = rd(aoss, kAossMboxSize);
	if (size == 0 || offset + size > kAossSize || sizeof(msg) + 4 > size) {
		IOLog("PDQcomPAS: aoss: invalid mailbox offset 0x%x size 0x%x\n", offset, size);
		goto out;
	}

	wr(aoss, kAossUcoreLinkStateAck, rd(aoss, kAossUcoreLinkState));
	wr(aoss, kAossLinkState, kAossStateUp);
	wr(ipcc, kIpccSendId, kAossClient << 16 | kAossSignal);
	if (!waitFor(aoss, kAossLinkStateAck, kAossStateUp)) {
		IOLog("PDQcomPAS: aoss: no link state ack\n");
		goto out;
	}
	wr(aoss, kAossChState, kAossStateUp);
	wr(ipcc, kIpccSendId, kAossClient << 16 | kAossSignal);
	if (!waitFor(aoss, kAossUcoreChState, kAossStateUp)) {
		IOLog("PDQcomPAS: aoss: the channel did not open\n");
		goto out;
	}
	wr(aoss, kAossUcoreChStateAck, kAossStateUp);
	wr(ipcc, kIpccSendId, kAossClient << 16 | kAossSignal);
	if (!waitFor(aoss, kAossChStateAck, kAossStateUp)) {
		IOLog("PDQcomPAS: aoss: no channel ack\n");
		goto out;
	}
	IOLog("PDQcomPAS: aoss qmp link up, mailbox offset 0x%x size 0x%x\n", offset, size);

	bzero(msg, sizeof(msg));
	snprintf(msg, sizeof(msg), "{class: image, res: load_state, name: adsp, val: on}");
	for (unsigned i = 0; i < sizeof(msg); i += 4) {
		uint32_t w;

		memcpy(&w, msg + i, 4);
		wr(aoss, offset + 4 + i, w);
	}
	wr(aoss, offset, sizeof(msg));
	wr(ipcc, kIpccSendId, kAossClient << 16 | kAossSignal);
	ok = waitFor(aoss, offset, 0);
	if (!ok)
		wr(aoss, offset, 0);
	IOLog("PDQcomPAS: aoss load_state adsp on: %s\n", ok ? "sent" : "timed out");
out:
	OSSafeReleaseNULL(aossMap);
	OSSafeReleaseNULL(ipccMap);
	return ok;
}

// the entries of an smp2p item, read word by word
static void
smp2pSnapshot(volatile uint32_t *item, uint32_t w[kSmp2pWords])
{
	for (unsigned i = 0; i < kSmp2pWords; i++)
		w[i] = item[i];
}

static void
smp2pLog(const char *tag, const uint32_t w[kSmp2pWords])
{
	uint32_t valid = w[3] >> 16;

	IOLog("PDQcomPAS: smp2p %s: magic 0x%x version %u features 0x%x pids %u %u entries %u of %u flags 0x%x\n", tag,
	    w[0], w[1] & 0xff, w[1] >> 8, w[2] & 0xffff, w[2] >> 16, valid, w[3] & 0xffff, w[4]);
	for (uint32_t e = 0; e < valid && e < 16; e++) {
		char name[17];

		memcpy(name, &w[5 + e * 5], 16);
		name[16] = '\0';
		IOLog("PDQcomPAS: smp2p %s: entry %u \"%s\" value 0x%x\n", tag, e, name, w[5 + e * 5 + 4]);
	}
}

// read only, the item the adsp writes is the first of the pair in qcom,smem
// true when the smp2p item changed, a started adsp resets it and a stale one stays the same
static bool
watchSmp2p(PDQcomSMEMService *smem, unsigned durationMs)
{
	uint32_t last[kSmp2pWords] = {}, now[kSmp2pWords];
	bool have = false, changed = false;

	for (unsigned ms = 0; ms < durationMs; ms += 5) {
		uint32_t size = 0;
		volatile uint32_t *item = (volatile uint32_t *)smem->getItem(kPDQcomSMEMHostAdsp, kSmp2pRemoteItem, &size);

		if (item != NULL && size >= kSmp2pWords * 4) {
			smp2pSnapshot(item, now);
			if (!have || memcmp(now, last, sizeof(now)) != 0) {
				smp2pLog(have ? "change" : "first", now);
				changed = changed || have;
				memcpy(last, now, sizeof(now));
				have = true;
			}
		}
		IOSleep(5);
	}
	IOLog("PDQcomPAS: smp2p watch ended, item 0x%x %s\n", kSmp2pRemoteItem,
	    !have ? "never appeared" : changed ? "changed" : "did not change");
	return changed;
}

// a firmware name from the device tree, else the default
static void
firmwareName(IORegistryEntry *node, unsigned idx, const char *fallback, char *out, size_t len)
{
	OSData *fn = node != NULL ? OSDynamicCast(OSData, node->getProperty("firmware-name")) : NULL;
	const char *s = fn != NULL ? (const char *)fn->getBytesNoCopy() : NULL;
	size_t total = fn != NULL ? fn->getLength() : 0, off = 0;

	for (unsigned i = 0; s != NULL && i < idx && off < total; i++)
		off += strnlen(s + off, total - off) + 1;
	if (s != NULL && off < total && strncmp(s + off, "qcom/x1e80100/", 14) == 0 &&
	    strnlen(s + off, total - off) < len)
		strlcpy(out, s + off, len);
	else
		strlcpy(out, fallback, len);
}

static void
publishReady(const char *why)
{
	IOLog("PDQcomPAS: publishing %s: %s\n", kReadyResource, why);
	IOService::publishResource(kReadyResource);
}

void
PDQcomPAS::bootThread(void)
{
	IORegistryEntry *node = findCompatible("qcom,x1e80100-adsp-pas");
	PDQcomSCM *scm = PDQcomSCM::copy(60ULL * NSEC_PER_SEC);
	PDQcomSMEMService *smem = PDQcomSMEMService::copy(60ULL * NSEC_PER_SEC);
	Image main = { "main", kPasAdsp }, dtb = { "dtb", kPasAdspDtb };
	Region mainRegion = {}, dtbRegion = {};
	char mainName[128], dtbName[128];
	uint64_t arg, res[3];
	uint32_t settleMs = 3000;
	bool started = false, held = false;
	int64_t r;

	IOLog("PDQcomPAS: remoteproc node %s, scm %s, smem %s\n", node != NULL ? "found" : "missing",
	    scm != NULL ? "found" : "missing", smem != NULL ? "found" : "missing");
	if (scm == NULL || smem == NULL)
		goto out;

	firmwareName(node, 0, kDefaultMain, mainName, sizeof(mainName));
	firmwareName(node, 1, kDefaultDtb, dtbName, sizeof(dtbName));
	if (!pickRegion(node, 0, kMainBase, kMainSize, "main", &mainRegion) ||
	    !pickRegion(node, 1, kDtbBase, kDtbSize, "dtb", &dtbRegion))
		goto out;

	if (!loadFirmware(dtbName, &dtb.fw, &dtb.fwLen) || !loadFirmware(mainName, &main.fw, &main.fwLen))
		goto out;
	if (!prepareImage(&dtb) || !prepareImage(&main))
		goto out;
	if (dtb.maxpa - dtb.minpa > dtbRegion.size || main.maxpa - main.minpa > mainRegion.size) {
		IOLog("PDQcomPAS: an image is larger than its carve-out\n");
		goto out;
	}
	if (!mapRegion(&dtbRegion) || !mapRegion(&mainRegion)) {
		IOLog("PDQcomPAS: cannot map the carve-outs\n");
		goto out;
	}

	{
		uint32_t size = 0;
		volatile uint32_t *item = (volatile uint32_t *)smem->getItem(kPDQcomSMEMHostAdsp, kSmp2pRemoteItem, &size);
		uint32_t w[kSmp2pWords];

		if (item != NULL && size >= kSmp2pWords * 4) {
			smp2pSnapshot(item, w);
			smp2pLog("before", w);
		} else {
			IOLog("PDQcomPAS: smp2p item 0x%x is not in smem yet\n", kSmp2pRemoteItem);
		}
	}

	IOLog("PDQcomPAS: power domains and the interconnect have no driver here and are left as the firmware set them\n");
	// a cpu in psci retention during the boot resets the soc
	ml_psci_idle_hold(true);
	held = true;
	if (!aossLoadState())
		goto out;

	arg = kPasAdspLite;
	r = scm->call(PDQcomSCM::fid(2, 2, kPasShutdown), PDQcomSCM::argInfo(1), &arg, 1, res);
	IOLog("PDQcomPAS: shutdown lite pas 0x%x: status %lld res 0x%llx\n", kPasAdspLite, r, res[0]);

	if (!loadImage(scm, &dtb, &dtbRegion)) {
		IOLog("PDQcomPAS: dtb image failed, the adsp is not started\n");
		goto out;
	}
	if (!loadImage(scm, &main, &mainRegion)) {
		IOLog("PDQcomPAS: main image failed\n");
		goto out;
	}
	IOLog("PDQcomPAS: auth_and_reset done, watching smp2p for %u ms\n", settleMs);
	started = watchSmp2p(smem, settleMs);
	if (!started)
		IOLog("PDQcomPAS: the adsp did not answer on smp2p, it is not treated as running\n");
out:
	if (held)
		ml_psci_idle_hold(false);
	if (dtb.fw != NULL)
		IOFreeData(dtb.fw, dtb.fwLen);
	if (main.fw != NULL)
		IOFreeData(main.fw, main.fwLen);
	OSSafeReleaseNULL(node);
	if (started)
		IOService::publishResource(kRunningResource);
	publishReady(started ? "the adsp is started" : "the adsp is not running");
	// the metadata buffers, the carve-out mappings and the services stay as they are
	IOLog("PDQcomPAS: done\n");
	thread_terminate(current_thread());
}

static void
bootEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomPAS *>(arg)->bootThread();
}

bool
PDQcomPAS::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	// the platform expert can replace the root compatible, the board's own list stays in pd,board-compatible
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;

	// later than early boot the adsp reset of the usb-c ports takes the usb root disk away
	if (!loaderHas(kDefaultMain) || !loaderHas(kDefaultDtb)) {
		IOLog("PDQcomPAS: the loader gave no adsp firmware, the adsp is not started\n");
		publishReady("no firmware");
		return true;
	}
	IOLog("PDQcomPAS: starting the adsp boot thread\n");
	if (kernel_thread_start(bootEntry, this, &th) != KERN_SUCCESS) {
		publishReady("no boot thread");
		return false;
	}
	thread_deallocate(th);
	return true;
}
