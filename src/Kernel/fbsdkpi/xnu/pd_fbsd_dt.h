// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// a device-tree nub's register windows and interrupts, for the FreeBSD drivers on platform devices
// the same walk as PDDRMPlatformDevice.cpp
#ifndef PD_FBSD_DT_H
#define PD_FBSD_DT_H

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>

#include "pd_fbsd_attach.h"

static uint32_t
pd_dt_u32(IORegistryEntry *e, const char *name, uint32_t def)
{
	OSData *d = e != NULL ? OSDynamicCast(OSData, e->getProperty(name)) : NULL;
	return d != NULL && d->getLength() >= 4 ? *(const uint32_t *)d->getBytesNoCopy() : def;
}

// one address or size field as the loader stored it: one cell a u32, two cells a native u64
static uint64_t
pd_dt_field(const uint8_t *p, uint32_t cells)
{
	if (cells == 2)
		return *(const uint64_t *)p;
	return cells == 1 ? *(const uint32_t *)p : 0;
}

// an address on the bus below parent, carried up through every ranges property to the cpu
static bool
pd_dt_translate(IORegistryEntry *bus, uint64_t *addr)
{
	while (bus != NULL) {
		IORegistryEntry *up = bus->getParentEntry(gIODTPlane);
		if (up == NULL)
			return true;
		OSData *r = OSDynamicCast(OSData, bus->getProperty("ranges"));
		if (r == NULL)
			return true;
		if (r->getLength() != 0) {
			uint32_t ca = pd_dt_u32(bus, "#address-cells", 2), cs = pd_dt_u32(bus, "#size-cells", 1);
			uint32_t pa = pd_dt_u32(up, "#address-cells", 2);
			uint32_t tuple = 4 * (ca + pa + cs);
			const uint8_t *p = (const uint8_t *)r->getBytesNoCopy();
			bool hit = false;
			for (uint32_t off = 0; tuple != 0 && off + tuple <= r->getLength(); off += tuple) {
				uint64_t child = pd_dt_field(p + off, ca), parent = pd_dt_field(p + off + 4 * ca, pa);
				uint64_t size = pd_dt_field(p + off + 4 * (ca + pa), cs);
				if (*addr >= child && *addr - child < size) {
					*addr = *addr - child + parent;
					hit = true;
					break;
				}
			}
			if (!hit)
				return false;
		}
		bus = up;
	}
	return true;
}

// the node's reg windows, platform nubs here often carry no IODeviceMemory of their own
static int
pd_dt_reg(IORegistryEntry *node, struct pd_fbsd_platform *pd)
{
	IORegistryEntry *bus = node->getParentEntry(gIODTPlane);
	OSData *reg = OSDynamicCast(OSData, node->getProperty("reg"));
	uint32_t ac = pd_dt_u32(bus, "#address-cells", 2), sc = pd_dt_u32(bus, "#size-cells", 1);
	uint32_t tuple = 4 * (ac + sc);

	if (reg == NULL || tuple == 0)
		return 0;
	const uint8_t *p = (const uint8_t *)reg->getBytesNoCopy();
	for (uint32_t off = 0; off + tuple <= reg->getLength() && pd->nmem < PD_FBSD_MAX_MEM; off += tuple) {
		uint64_t addr = pd_dt_field(p + off, ac), size = pd_dt_field(p + off + 4 * ac, sc);
		if (!pd_dt_translate(bus, &addr))
			continue;
		pd->mem_phys[pd->nmem] = addr;
		pd->mem_size[pd->nmem] = size;
		pd->nmem++;
	}
	return pd->nmem;
}

// a three-cell gic specifier (type, number, flags) becomes the one-word intid the gic controller indexes
// by: spis start at intid 32 and ppis at 16 (arm gic architecture), type 0 is an spi, 1 a ppi
static void
pd_dt_gic_intids(IOService *nub, const char *who)
{
	OSArray *specs = OSDynamicCast(OSArray, nub->getProperty(gIOInterruptSpecifiersKey));
	OSArray *out;

	if (specs == NULL || specs->getCount() == 0)
		return;
	out = OSArray::withCapacity(specs->getCount());
	for (unsigned int i = 0; out != NULL && i < specs->getCount(); i++) {
		OSData *d = OSDynamicCast(OSData, specs->getObject(i));
		if (d == NULL || d->getLength() != 3 * sizeof(uint32_t) ||
		    ((const uint32_t *)d->getBytesNoCopy())[0] > 1) {
			out->release();
			return;
		}
		const uint32_t *c = (const uint32_t *)d->getBytesNoCopy();
		uint32_t intid = c[1] + (c[0] == 0 ? 32 : 16);
		OSData *n = OSData::withBytes(&intid, sizeof(intid));
		out->setObject(n);
		n->release();
	}
	if (out != NULL) {
		nub->setProperty(gIOInterruptSpecifiersKey, out);
		// a nub resolved before this still points at the three-cell data
		for (int i = 0; nub->_interruptSources != NULL && i < nub->_numInterruptSources && i < (int)out->getCount(); i++) {
			if (nub->_interruptSources[i].vectorData != NULL)
				nub->_interruptSources[i].vectorData = OSDynamicCast(OSData, out->getObject(i));
		}
		IOLog("%s: %u gic specifiers as intids, first %u\n", who, out->getCount(),
		    *(const uint32_t *)OSDynamicCast(OSData, out->getObject(0))->getBytesNoCopy());
		out->release();
	}
}

#endif
