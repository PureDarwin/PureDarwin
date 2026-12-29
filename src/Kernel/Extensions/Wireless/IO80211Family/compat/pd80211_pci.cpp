// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PureDarwin Project
// the pci and bus_dma calls of openbsd's wi-fi drivers over an IOPCIDevice, and their firmware files

#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <sys/vnode.h>
#include <sys/fcntl.h>
#include <sys/kpi_mbuf.h>

#include "pd80211_pci.h"

extern "C" {
void *pd80211_malloc(size_t, int, int);
void pd80211_free(void *, int, size_t);
void pd80211_lock(void);
void pd80211_unlock(void);
vnode_t vfs_rootvnode(void);
}

#define ROOT_WAIT_S		90

static bool rootMounted()
{
	vnode_t root = vfs_rootvnode();

	if (root == NULLVP)
		return false;
	vnode_put(root);
	return true;
}

// firmware comes off the root file system, a driver starting before it waits
bool pd80211_wait_for_root(void)
{
	for (int i = 0; i < ROOT_WAIT_S * 10 && !rootMounted(); i++)
		IOSleep(100);
	return rootMounted();
}

// if we can take and give back a granule then the host has dma32 to lend
static void probeDMA32(struct pd80211_pci *t)
{
	const OSSymbol *alloc = OSSymbol::withCStringNoCopy("PDAllocateDMA32");
	const OSSymbol *release = OSSymbol::withCStringNoCopy("PDFreeDMA32");
	UInt64 physical = 0;
	void *address = NULL;

	if (alloc != NULL && release != NULL &&
	    t->pci->callPlatformFunction(alloc, false, (void *)(uintptr_t)2048, NULL, &physical,
	    &address) == kIOReturnSuccess) {
		t->pci->callPlatformFunction(release, false, (void *)(uintptr_t)physical,
		    (void *)(uintptr_t)2048, NULL, NULL);
		t->allocSym = alloc;
		t->freeSym = release;
		IOLog("%s: dma32 from the pci host, first block at 0x%llx\n", t->owner->getName(),
		    (unsigned long long)physical);
		return;
	}
	OSSafeReleaseNULL(alloc);
	OSSafeReleaseNULL(release);
	IOLog("%s: the pci host has no dma32, bus_dma through IODMACommand\n", t->owner->getName());
}

bool pd80211_pci_attach(struct pd80211_pci *t, IOService *owner, IOPCIDevice *pci,
    struct pci_attach_args *pa)
{
	if (!pci->open(owner)) {
		IOLog("%s: cannot open the pci device\n", owner->getName());
		return false;
	}
	t->loop = IOWorkLoop::workLoop();
	if (t->loop == NULL) {
		pci->close(owner);
		return false;
	}
	t->owner = owner;
	t->pci = pci;
	probeDMA32(t);

	bzero(pa, sizeof(*pa));
	pa->pa_pc = t;
	pa->pa_tag = t;
	pa->pa_dmat = t;
	pa->pa_id = pci->configRead32(kIOPCIConfigVendorID);
	IOLog("%s: pci %04x:%04x\n", owner->getName(), pa->pa_id & 0xffff, pa->pa_id >> 16);
	return true;
}

void pd80211_pci_stop_intrs(struct pd80211_pci *t)
{
	for (int i = 0; i < PD80211_PCI_MAX_INTRS; i++)
		pci_intr_disestablish(t, &t->intrs[i]);
}

void pd80211_pci_detach(struct pd80211_pci *t)
{
	if (t->allocSym != NULL)
		IOLog("%s: dma32 %llu KiB still in use at teardown, peak %llu KiB\n", t->owner->getName(),
		    t->inUse / 1024, t->peak / 1024);
	OSSafeReleaseNULL(t->allocSym);
	OSSafeReleaseNULL(t->freeSym);
	for (int i = 0; i < PD80211_PCI_MAX_BARS; i++)
		OSSafeReleaseNULL(t->bars[i]);
	OSSafeReleaseNULL(t->loop);
	t->pci->close(t->owner);
}

int pd80211_loadfirmware(const char *dir, const char *name, u_char **bufp, size_t *sizep)
{
	char path[MAXPATHLEN];
	vfs_context_t ctx;
	vnode_t vp = NULLVP;
	struct vnode_attr va;
	u_char *buf = NULL;
	size_t len = 0;
	int error, resid = 0;

	if (!rootMounted())
		return ENOENT;
	snprintf(path, sizeof(path), "/Library/Firmware/%s/%s", dir, name);
	ctx = vfs_context_create(NULL);
	error = vnode_open(path, FREAD, 0, 0, &vp, ctx);
	if (error != 0) {
		vfs_context_rele(ctx);
		return error;
	}

	VATTR_INIT(&va);
	VATTR_WANTED(&va, va_data_size);
	error = vnode_getattr(vp, &va, ctx);
	if (error == 0 && (va.va_data_size == 0 || va.va_data_size > 32 * 1024 * 1024))
		error = EFBIG;
	if (error == 0) {
		len = (size_t)va.va_data_size;
		buf = (u_char *)pd80211_malloc(len, 2, 0);
		if (buf == NULL)
			error = ENOMEM;
	}
	if (error == 0) {
		error = vn_rdwr(UIO_READ, vp, (caddr_t)buf, (int)len, 0, UIO_SYSSPACE, 0,
		    vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
		if (error == 0 && resid != 0)
			error = EIO;
	}

	vnode_close(vp, FREAD, ctx);
	vfs_context_rele(ctx);
	if (error != 0) {
		if (buf != NULL)
			pd80211_free(buf, 2, len);
		return error;
	}
	*bufp = buf;
	*sizep = len;
	return 0;
}

// config space

pcireg_t pci_conf_read(pci_chipset_tag_t pc, pcitag_t tag, int reg)
{
	return tag->pci->configRead32(reg);
}

void pci_conf_write(pci_chipset_tag_t pc, pcitag_t tag, int reg, pcireg_t val)
{
	tag->pci->configWrite32(reg, val);
}

int pci_get_capability(pci_chipset_tag_t pc, pcitag_t tag, int capid, int *offp, pcireg_t *valp)
{
	IOPCIDevice *pci = tag->pci;
	UInt8 off = 0;

	if (pci->findPCICapability((UInt8)capid, &off) == 0 || off == 0)
		return 0;
	if (offp != NULL)
		*offp = off;
	if (valp != NULL)
		*valp = pci->configRead32(off);
	return 1;
}

pcireg_t pci_mapreg_type(pci_chipset_tag_t pc, pcitag_t tag, int reg)
{
	return tag->pci->configRead32(reg) & PCI_MAPREG_MEM_TYPE_64BIT;
}

int pci_mapreg_map(struct pci_attach_args *pa, int reg, pcireg_t type, int flags,
    bus_space_tag_t *tagp, bus_space_handle_t *handlep, bus_addr_t *basep,
    bus_size_t *sizep, bus_size_t maxsize)
{
	IOPCIDevice *pci = pa->pa_tag->pci;
	IOMemoryMap **bar = &pa->pa_tag->bars[(reg - PCI_MAPREG_START) / 4];
	IOMemoryMap *map;

	map = pci->mapDeviceMemoryWithRegister((UInt8)reg, kIOMapInhibitCache);
	if (map == NULL)
		return ENOMEM;
	OSSafeReleaseNULL(*bar);
	*bar = map;
	pci->setMemoryEnable(true);
	if (tagp != NULL)
		*tagp = 0;
	if (handlep != NULL)
		*handlep = (bus_space_handle_t)map->getVirtualAddress();
	if (basep != NULL)
		*basep = map->getPhysicalAddress();
	if (sizep != NULL)
		*sizep = map->getLength();
	return 0;
}

int pci_matchbyid(struct pci_attach_args *pa, const struct pci_matchid *ids, int n)
{
	for (int i = 0; i < n; i++) {
		if (PCI_VENDOR(pa->pa_id) == ids[i].pm_vid && PCI_PRODUCT(pa->pa_id) == ids[i].pm_pid)
			return 1;
	}
	return 0;
}

int pci_set_powerstate(pci_chipset_tag_t pc, pcitag_t tag, int state)
{
	IOPCIDevice *pci = tag->pci;
	UInt8 off = 0;

	if (pci->findPCICapability(0x01, &off) == 0 || off == 0)
		return 0;
	pci->configWrite16(off + 4, (pci->configRead16(off + 4) & ~3) | (state & 3));
	IODelay(10000);
	return 0;
}

// one msi vector, qwx falls back to it when the multi vector setup is refused

int pci_intr_enable_msivec(struct pci_attach_args *pa, int n)
{
	return 1;
}

int pci_intr_map_msi(struct pci_attach_args *pa, pci_intr_handle_t *ih)
{
	IOPCIDevice *pci = pa->pa_tag->pci;

	for (int i = 0; ; i++) {
		int type = 0;

		if (pci->getInterruptType(i, &type) != kIOReturnSuccess)
			break;
		if (type & kIOInterruptTypePCIMessaged) {
			ih->ih_index = i;
			return 0;
		}
	}
	return 1;
}

int pci_intr_map_msivec(struct pci_attach_args *pa, int vec, pci_intr_handle_t *ih)
{
	return vec == 0 ? pci_intr_map_msi(pa, ih) : 1;
}

int pci_intr_map(struct pci_attach_args *pa, pci_intr_handle_t *ih)
{
	ih->ih_index = 0;
	return 0;
}

const char *pci_intr_string(pci_chipset_tag_t pc, pci_intr_handle_t ih)
{
	return "msi";
}

// openbsd runs the handler at IPL_NET, here it runs on the work loop under the stack lock
static void intrAction(OSObject *target, IOInterruptEventSource *src, int count)
{
	struct pd80211_pci *t = (struct pd80211_pci *)src->getRefcon();

	// the first one proves the msi path: the chip's write reached the host's iMSI and the GIC
	if (t->intrCount == 0)
		IOLog("%s: first interrupt\n", t->owner->getName());
	t->intrCount += count;
	for (int i = 0; i < PD80211_PCI_MAX_INTRS; i++) {
		struct pd80211_pci_intr *in = &t->intrs[i];

		if (in->source != src)
			continue;
		pd80211_lock();
		in->fn(in->arg);
		pd80211_unlock();
	}
}

void *pci_intr_establish(pci_chipset_tag_t pc, pci_intr_handle_t ih, int level,
    int (*fn)(void *), void *arg, const char *name)
{
	struct pd80211_pci_intr *in = NULL;

	for (int i = 0; i < PD80211_PCI_MAX_INTRS && in == NULL; i++) {
		if (pc->intrs[i].source == NULL)
			in = &pc->intrs[i];
	}
	if (in == NULL)
		return NULL;
	in->fn = fn;
	in->arg = arg;
	in->source = IOInterruptEventSource::interruptEventSource(pc->owner, intrAction, pc->pci, ih.ih_index);
	if (in->source == NULL)
		return NULL;
	in->source->setRefcon(pc);
	if (pc->loop->addEventSource(in->source) != kIOReturnSuccess) {
		OSSafeReleaseNULL(in->source);
		return NULL;
	}
	pc->pci->setBusMasterEnable(true);
	in->source->enable();
	return in;
}

void pci_intr_disestablish(pci_chipset_tag_t pc, void *cookie)
{
	struct pd80211_pci_intr *in = (struct pd80211_pci_intr *)cookie;

	if (in == NULL || in->source == NULL)
		return;
	in->source->disable();
	pc->loop->removeEventSource(in->source);
	OSSafeReleaseNULL(in->source);
}

// bus_dma over IODMACommand, which also bounces what the 32-bit openbsd tag cannot reach

#define DMA_BITS	32

// dma32. Coherent memory (rings, firmware) comes mapped uncached from the host's block
// everything else bounces: the device sees a buffer in the block and the map copies in and out of it
#define DMA32_KEEP      (16 * 1024)
// a read is in flight: unload copies the bounce buffer back
#define DMA_COPYBACK    0x1
#define DMA32_LOG_MAX   8

static volatile SInt32 sDMA32Failures;

static int getDMA32(bus_dma_tag_t t, bus_size_t size, bus_size_t align, bus_addr_t *pa, void **va)
{
	UInt64 physical = 0, used, peak;
	void *address = NULL;
	IOReturn ret;

	// the host takes a power of two. Rounding up is always a valid alignment
	if (align > 1 && (align & (align - 1)))
		align = 1ULL << (64 - __builtin_clzll(align));
	ret = t->pci->callPlatformFunction(t->allocSym, false, (void *)(uintptr_t)size,
	    (void *)(uintptr_t)(align > 1 ? align : 0), &physical, &address);
	if (ret != kIOReturnSuccess) {
		if (OSIncrementAtomic(&sDMA32Failures) < DMA32_LOG_MAX)
			IOLog("%s: dma32 has no 0x%llx bytes aligned 0x%llx, %llu KiB in use (0x%x)\n",
			    t->owner->getName(), (unsigned long long)size, (unsigned long long)align,
			    t->inUse / 1024, ret);
		return ENOMEM;
	}
	used = __atomic_add_fetch(&t->inUse, size, __ATOMIC_RELAXED);
	peak = __atomic_load_n(&t->peak, __ATOMIC_RELAXED);
	while (peak < used &&
	    !__atomic_compare_exchange_n(&t->peak, &peak, used, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
		;
	*pa = physical;
	*va = address;
	return 0;
}

static void putDMA32(bus_dma_tag_t t, bus_addr_t pa, bus_size_t size)
{
	t->pci->callPlatformFunction(t->freeSym, false, (void *)(uintptr_t)pa, (void *)(uintptr_t)size,
	    NULL, NULL);
	__atomic_sub_fetch(&t->inUse, size, __ATOMIC_RELAXED);
}

// copies [off, off + len) of what the map was loaded with into its bounce buffer (or back out)
static void bounceCopy(bus_dmamap_t map, bus_size_t off, bus_size_t len, bool toDevice)
{
	UInt8 *bounce = (UInt8 *)map->_dm_bounce;
	mbuf_t m = (mbuf_t)map->_dm_mbuf;
	bus_size_t at = 0;

	if (off >= map->dm_mapsize)
		return;
	if (len > map->dm_mapsize - off)
		len = map->dm_mapsize - off;
	if (m == NULL) {
		UInt8 *buf = (UInt8 *)map->_dm_buf + off;

		if (toDevice)
			memcpy(bounce + off, buf, len);
		else
			memcpy(buf, bounce + off, len);
		return;
	}
	// at is where m's data starts in the map
	for (; m != NULL && len > 0; m = mbuf_next(m)) {
		bus_size_t mlen = mbuf_len(m);

		if (off < at + mlen) {
			bus_size_t skip = off - at;
			bus_size_t n = mlen - skip < len ? mlen - skip : len;
			UInt8 *data = (UInt8 *)mbuf_data(m) + skip;

			if (toDevice)
				memcpy(bounce + off, data, n);
			else
				memcpy(data, bounce + off, n);
			off += n;
			len -= n;
		}
		at += mlen;
	}
}

// buf or the chain m, len bytes in all, one segment in the bounce buffer
static int loadBounce(bus_dma_tag_t t, bus_dmamap_t map, void *buf, mbuf_t m, bus_size_t len,
    int flags)
{
	if (len > map->_dm_size)
		return EFBIG;
	if (map->_dm_bounce != NULL && map->_dm_bounce_len < len) {
		putDMA32(t, map->_dm_bounce_pa, map->_dm_bounce_len);
		map->_dm_bounce = NULL;
	}
	if (map->_dm_bounce == NULL) {
		bus_size_t size = map->_dm_size > DMA32_KEEP ? (len ? len : 1) : map->_dm_size;

		if (getDMA32(t, size, 0, &map->_dm_bounce_pa, &map->_dm_bounce) != 0)
			return ENOMEM;
		map->_dm_bounce_len = size;
	}
	map->_dm_buf = buf;
	map->_dm_mbuf = m;
	map->dm_segs[0].ds_addr = map->_dm_bounce_pa;
	map->dm_segs[0].ds_len = len;
	map->dm_nsegs = 1;
	map->dm_mapsize = len;
	// qwx doesn't always sync before it posts a tx buffer, nor before it reads an rx
	if (flags & BUS_DMA_READ)
		map->_dm_flags |= DMA_COPYBACK;
	else
		bounceCopy(map, 0, len, true);
	OSSynchronizeIO();
	return 0;
}

int bus_dmamap_create(bus_dma_tag_t t, bus_size_t size, int nsegs, bus_size_t maxsegsz,
    bus_size_t boundary, int flags, bus_dmamap_t *mapp)
{
	size_t len = sizeof(struct bus_dmamap) + (nsegs - 1) * sizeof(bus_dma_segment_t);
	bus_dmamap_t map = (bus_dmamap_t)IOMallocZero(len);

	if (map == NULL)
		return ENOMEM;
	map->_dm_maxsegs = nsegs;
	map->_dm_size = size;
	*mapp = map;
	return 0;
}

void bus_dmamap_unload(bus_dma_tag_t t, bus_dmamap_t map)
{
	IODMACommand *cmd = (IODMACommand *)map->_dm_cmd;
	IOMemoryDescriptor *md = (IOMemoryDescriptor *)map->_dm_md;

	if (cmd != NULL) {
		cmd->clearMemoryDescriptor(true);
		cmd->release();
	}
	if (md != NULL) {
		md->complete();
		md->release();
	}
	if (map->_dm_bounce != NULL) {
		// most of qwx's rx paths unload and read the mbuf without a POSTREAD
		if (map->_dm_flags & DMA_COPYBACK) {
			OSSynchronizeIO();
			bounceCopy(map, 0, map->dm_mapsize, false);
		}
		if (map->_dm_size > DMA32_KEEP) {
			putDMA32(t, map->_dm_bounce_pa, map->_dm_bounce_len);
			map->_dm_bounce = NULL;
		}
	}
	map->_dm_cmd = NULL;
	map->_dm_md = NULL;
	map->_dm_buf = NULL;
	map->_dm_mbuf = NULL;
	map->_dm_flags = 0;
	map->dm_nsegs = 0;
	map->dm_mapsize = 0;
}

void bus_dmamap_destroy(bus_dma_tag_t t, bus_dmamap_t map)
{
	bus_dmamap_unload(t, map);
	if (map->_dm_bounce != NULL)
		putDMA32(t, map->_dm_bounce_pa, map->_dm_bounce_len);
	IOFree(map, sizeof(struct bus_dmamap) + (map->_dm_maxsegs - 1) * sizeof(bus_dma_segment_t));
}

// md is retained by the map from here on
static int loadDescriptor(bus_dmamap_t map, IOMemoryDescriptor *md, bus_size_t len)
{
	IODMACommand *cmd;
	IODMACommand::Segment64 segs[8];
	UInt32 nsegs = map->_dm_maxsegs < 8 ? map->_dm_maxsegs : 8;
	UInt64 offset = 0;

	cmd = IODMACommand::withSpecification(kIODMACommandOutputHost64, DMA_BITS, 0,
	    IODMACommand::kMapped, 0, 1);
	// IODMACommand panics on a descriptor that is not wired
	if (cmd == NULL || md->prepare() != kIOReturnSuccess) {
		OSSafeReleaseNULL(cmd);
		md->release();
		return ENOMEM;
	}
	if (cmd->setMemoryDescriptor(md, true) != kIOReturnSuccess ||
	    cmd->genIOVMSegments(&offset, segs, &nsegs) != kIOReturnSuccess) {
		cmd->clearMemoryDescriptor(true);
		cmd->release();
		md->complete();
		md->release();
		return ENOMEM;
	}
	// more segments than the map has is EFBIG, which qwx answers with m_defrag
	if (offset < len) {
		cmd->clearMemoryDescriptor(true);
		cmd->release();
		md->complete();
		md->release();
		return EFBIG;
	}
	for (UInt32 i = 0; i < nsegs; i++) {
		map->dm_segs[i].ds_addr = segs[i].fIOVMAddr;
		map->dm_segs[i].ds_len = segs[i].fLength;
	}
	map->dm_nsegs = (int)nsegs;
	map->dm_mapsize = len;
	map->_dm_cmd = cmd;
	map->_dm_md = md;
	return 0;
}

int bus_dmamap_load(bus_dma_tag_t t, bus_dmamap_t map, void *buf, bus_size_t len, void *p, int flags)
{
	IOMemoryDescriptor *md;

	if (t->allocSym != NULL)
		return loadBounce(t, map, buf, NULL, len, flags);
	md = IOMemoryDescriptor::withAddressRange((mach_vm_address_t)buf, len, kIODirectionInOut,
	    kernel_task);
	if (md == NULL)
		return ENOMEM;
	return loadDescriptor(map, md, len);
}

int bus_dmamap_load_mbuf(bus_dma_tag_t t, bus_dmamap_t map, struct mbuf *m, int flags)
{
	mbuf_t mb = (mbuf_t)m;
	IOMemoryDescriptor *md;

	// the bounce buffer is one segment whatever the mbufs are
	if (t->allocSym != NULL) {
		bus_size_t len = 0;

		for (mbuf_t n = mb; n != NULL; n = mbuf_next(n))
			len += mbuf_len(n);
		return loadBounce(t, map, NULL, mb, len, flags);
	}

	if (mbuf_next(mb) != NULL)
		return EFBIG;
	// openbsd loads an empty mbuf as no segment, a descriptor of 0 bytes does not exist
	if (mbuf_len(mb) == 0) {
		map->dm_nsegs = 0;
		map->dm_mapsize = 0;
		return 0;
	}
	md = IOMemoryDescriptor::withAddressRange((mach_vm_address_t)mbuf_data(mb), mbuf_len(mb),
	    kIODirectionInOut, kernel_task);
	if (md == NULL)
		return ENOMEM;
	return loadDescriptor(map, md, mbuf_len(mb));
}

int bus_dmamap_load_raw(bus_dma_tag_t t, bus_dmamap_t map, bus_dma_segment_t *segs, int nsegs,
    bus_size_t size, int flags)
{
	IOMemoryDescriptor *md = (IOMemoryDescriptor *)segs[0]._ds_mem;

	if (nsegs != 1)
		return EINVAL;
	// dma32 memory is the device's already
	if (segs[0]._ds_va != NULL) {
		map->dm_segs[0].ds_addr = segs[0].ds_addr;
		map->dm_segs[0].ds_len = size;
		map->dm_nsegs = 1;
		map->dm_mapsize = size;
		return 0;
	}
	if (md == NULL)
		return EINVAL;
	md->retain();
	return loadDescriptor(map, md, size);
}

void bus_dmamap_sync(bus_dma_tag_t t, bus_dmamap_t map, bus_addr_t off, bus_size_t len, int ops)
{
	IODMACommand *cmd = (IODMACommand *)map->_dm_cmd;

	if (map->_dm_bounce != NULL) {
		if (ops & BUS_DMASYNC_PREWRITE)
			bounceCopy(map, off, len, true);
		if (ops & BUS_DMASYNC_PREREAD)
			map->_dm_flags |= DMA_COPYBACK;
		if (ops & BUS_DMASYNC_POSTREAD) {
			OSSynchronizeIO();
			bounceCopy(map, off, len, false);
			// all of it is in the mbuf now, unload has nothing left to copy
			if (off == 0 && len >= map->dm_mapsize)
				map->_dm_flags &= ~DMA_COPYBACK;
		}
	} else if (cmd != NULL) {
		if (ops & (BUS_DMASYNC_PREWRITE | BUS_DMASYNC_PREREAD))
			cmd->synchronize(kIODirectionOut);
		if (ops & BUS_DMASYNC_POSTREAD)
			cmd->synchronize(kIODirectionIn);
	}
	// dma32 is mapped uncached: this orders the cpu's ring writes before the doorbell
	OSSynchronizeIO();
}

int bus_dmamem_alloc_range(bus_dma_tag_t t, bus_size_t size, bus_size_t align, bus_size_t boundary,
    bus_dma_segment_t *segs, int nsegs, int *rsegs, int flags, bus_addr_t low, bus_addr_t high)
{
	IOBufferMemoryDescriptor *bmd;
	mach_vm_address_t mask = high;

	if (t->allocSym != NULL) {
		bus_addr_t pa;
		void *va;

		// openbsd's bus_dmamem_alloc hands out whole pages, and the chip expects that: BHI
		// ignored a 2 KiB-aligned image. 4 KiB is openbsd's arm64 page and the chip's
		if (align < 4096)
			align = 4096;
		if (getDMA32(t, size, align, &pa, &va) != 0)
			return ENOMEM;
		if (pa < low || pa + size - 1 > high) {
			putDMA32(t, pa, size);
			return ENOMEM;
		}
		bzero(va, size);
		segs[0].ds_addr = pa;
		segs[0].ds_len = size;
		segs[0]._ds_mem = NULL;
		segs[0]._ds_va = va;
		*rsegs = 1;
		return 0;
	}

	// an aligned physical mask is how iokit asks for alignment
	if (align > 1)
		mask &= ~(mach_vm_address_t)(align - 1);
	bmd = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous, size, mask);
	if (bmd == NULL)
		return ENOMEM;
	if (bmd->prepare() != kIOReturnSuccess) {
		bmd->release();
		return ENOMEM;
	}
	bzero(bmd->getBytesNoCopy(), size);
	segs[0].ds_addr = bmd->getPhysicalAddress();
	segs[0].ds_len = size;
	segs[0]._ds_mem = bmd;
	segs[0]._ds_va = NULL;
	*rsegs = 1;
	return 0;
}

int bus_dmamem_alloc(bus_dma_tag_t t, bus_size_t size, bus_size_t align, bus_size_t boundary,
    bus_dma_segment_t *segs, int nsegs, int *rsegs, int flags)
{
	return bus_dmamem_alloc_range(t, size, align, boundary, segs, nsegs, rsegs, flags, 0,
	    (1ULL << DMA_BITS) - 1);
}

void bus_dmamem_free(bus_dma_tag_t t, bus_dma_segment_t *segs, int nsegs)
{
	IOBufferMemoryDescriptor *bmd = (IOBufferMemoryDescriptor *)segs[0]._ds_mem;

	if (segs[0]._ds_va != NULL) {
		putDMA32(t, segs[0].ds_addr, segs[0].ds_len);
	} else if (bmd != NULL) {
		bmd->complete();
		bmd->release();
	}
	segs[0]._ds_mem = NULL;
	segs[0]._ds_va = NULL;
}

int bus_dmamem_map(bus_dma_tag_t t, bus_dma_segment_t *segs, int nsegs, size_t size, caddr_t *kvap, int flags)
{
	IOBufferMemoryDescriptor *bmd = (IOBufferMemoryDescriptor *)segs[0]._ds_mem;

	// dma32 memory is mapped already
	if (segs[0]._ds_va != NULL)
		*kvap = (caddr_t)segs[0]._ds_va;
	else if (bmd != NULL)
		*kvap = (caddr_t)bmd->getBytesNoCopy();
	else
		return EINVAL;
	return 0;
}

void bus_dmamem_unmap(bus_dma_tag_t t, caddr_t kva, size_t size)
{
}
