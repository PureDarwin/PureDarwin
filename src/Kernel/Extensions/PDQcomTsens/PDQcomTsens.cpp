// PDQcomTsens.cpp - on-die temperature sensors of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The status register layout follows register reads on the x1e80100 compared with the temperatures
// that the running system reported at the same time.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOPlatformExpert.h>
#include <pexpert/pexpert.h>

#include "PDQcomTsens.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomTsens, IOService);

enum {
	kStatus = 0xa0,
	kValid = 1u << 21,
	kChannels = 16,
	kPollMs = 1000,
	kCriticalTicks = 3,
	kDefaultCritical = 115000,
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

static const uint32_t *
cells(IORegistryEntry *e, const char *name, size_t len)
{
	OSData *d = e != NULL ? OSDynamicCast(OSData, e->getProperty(name)) : NULL;

	return d != NULL && d->getLength() == len ? (const uint32_t *)d->getBytesNoCopy() : NULL;
}

static uint32_t
phandleOf(IORegistryEntry *e)
{
	const uint32_t *p = cells(e, "phandle", 4);

	if (p == NULL)
		p = cells(e, "AAPL,phandle", 4);
	return p != NULL ? p[0] : 0;
}

void
PDQcomTsens::findControllers(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *e;
	OSIterator *it = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;

	while (it != NULL && fNumCtl < kMaxControllers && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		OSData *reg = OSDynamicCast(OSData, e->getProperty("reg"));
		Controller *c = &fCtl[fNumCtl];
		IOMemoryDescriptor *md;
		uint64_t base;

		if (!compatHas(OSDynamicCast(OSData, e->getProperty("compatible")), "qcom,tsens-v2") || reg == NULL)
			continue;
		// the first reg entry is the sensor status block, with two or one address cells
		if (reg->getLength() >= 16)
			base = *(const uint64_t *)reg->getBytesNoCopy();
		else if (reg->getLength() >= 8)
			base = *(const uint32_t *)reg->getBytesNoCopy();
		else
			continue;
		md = IOMemoryDescriptor::withPhysicalAddress(base, 0x1000, kIODirectionIn);
		c->map = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
		OSSafeReleaseNULL(md);
		if (c->map == NULL) {
			IOLog("PDQcomTsens: cannot map 0x%llx\n", base);
			continue;
		}
		c->tm = (volatile uint32_t *)c->map->getVirtualAddress();
		c->phandle = phandleOf(e);
		fNumCtl++;
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(root);
}

static int32_t
criticalTrip(IORegistryEntry *zone)
{
	IORegistryEntry *trips = zone->childFromPath("trips", gIODTPlane), *t;
	OSIterator *it = trips != NULL ? trips->getChildIterator(gIODTPlane) : NULL;
	int32_t mc = kDefaultCritical;

	while (it != NULL && (t = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		OSData *type = OSDynamicCast(OSData, t->getProperty("type"));
		const uint32_t *temp = cells(t, "temperature", 4);

		if (type != NULL && temp != NULL && strncmp((const char *)type->getBytesNoCopy(), "critical", type->getLength()) == 0)
			mc = (int32_t)temp[0];
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(trips);
	return mc;
}

// Each thermal zone names one sensor as <controller phandle, channel>.
void
PDQcomTsens::findZones(void)
{
	IORegistryEntry *zones = IORegistryEntry::fromPath("/thermal-zones", gIODTPlane), *z;
	OSIterator *it = zones != NULL ? zones->getChildIterator(gIODTPlane) : NULL;

	while (it != NULL && fNumSensors < kMaxSensors && (z = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		const uint32_t *ts = cells(z, "thermal-sensors", 8);
		Sensor *s = &fSensor[fNumSensors];
		const char *name = z->getName(gIODTPlane), *suffix;
		size_t len;

		if (ts == NULL || ts[1] >= kChannels || name == NULL)
			continue;
		for (s->ctl = 0; s->ctl < fNumCtl && fCtl[s->ctl].phandle != ts[0]; s->ctl++)
			;
		if (s->ctl == fNumCtl)
			continue;
		len = strlen(name);
		suffix = len > 8 ? name + len - 8 : NULL;
		if (suffix != NULL && strcmp(suffix, "-thermal") == 0)
			len -= 8;
		if (len >= sizeof(s->name))
			len = sizeof(s->name) - 1;
		memcpy(s->name, name, len);
		s->name[len] = '\0';
		s->id = ts[1];
		s->critical = criticalTrip(z);
		s->hotTicks = 0;
		fNumSensors++;
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(zones);
}

// Bits 11:0 are tenths of a degree, signed. Bit 21 is clear while the channel converts.
bool
PDQcomTsens::read(const Sensor *s, int32_t *mc)
{
	for (int tries = 0; tries < 3; tries++) {
		uint32_t v = fCtl[s->ctl].tm[(kStatus >> 2) + s->id];

		if (v & kValid) {
			int32_t t = (int32_t)(v & 0xfff);

			if (t & 0x800)
				t -= 0x1000;
			*mc = t * 100;
			return true;
		}
	}
	return false;
}

void
PDQcomTsens::run(void)
{
	findControllers();
	findZones();
	IOLog("PDQcomTsens: %u controllers, %u sensors\n", fNumCtl, fNumSensors);
	if (fNumSensors == 0)
		goto done;

	for (;;) {
		OSDictionary *temps = OSDictionary::withCapacity(fNumSensors);
		int32_t hottest = INT32_MIN;

		for (unsigned i = 0; i < fNumSensors && temps != NULL; i++) {
			Sensor *s = &fSensor[i];
			OSNumber *n;
			int32_t mc;

			if (!read(s, &mc))
				continue;
			if (mc > hottest)
				hottest = mc;
			if ((n = OSNumber::withNumber((unsigned long long)(int64_t)mc, 32)) != NULL) {
				temps->setObject(s->name, n);
				n->release();
			}
			s->hotTicks = mc >= s->critical ? s->hotTicks + 1 : 0;
			if (s->hotTicks >= kCriticalTicks) {
				IOLog("PDQcomTsens: %s at %d mC for %u s, critical trip %d mC, powering off\n",
				    s->name, mc, kCriticalTicks * kPollMs / 1000, s->critical);
				IOSleep(500);
				PEHaltRestart(kPEHaltCPU);
			}
		}
		if (temps != NULL) {
			setProperty("Temperatures", temps);
			temps->release();
		}
		if (hottest != INT32_MIN)
			setProperty("MaxTemperature", (unsigned long long)(int64_t)hottest, 32);
		IOSleep(kPollMs);
	}
done:
	IOLog("PDQcomTsens: thread ended\n");
	thread_terminate(current_thread());
}

static void
runEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomTsens *>(arg)->run();
}

bool
PDQcomTsens::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	registerService();
	if (kernel_thread_start(runEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomTsens::free(void)
{
	for (unsigned i = 0; i < fNumCtl; i++)
		OSSafeReleaseNULL(fCtl[i].map);
	super::free();
}
