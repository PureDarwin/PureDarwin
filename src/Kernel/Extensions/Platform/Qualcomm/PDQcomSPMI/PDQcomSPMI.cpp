// PDQcomSPMI.cpp - spmi pmic arbiter and pmic adc of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The adc sequence, the channel list and the conversions follow spmi bus traces on the x1e80100,
// compared with the values that the running system reported at the same time.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>

#include "PDQcomSPMI.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomSPMI, IOService);

IOReturn
PDQcomSPMI::callPlatformFunction(const OSSymbol *function, bool wait,
    void *param1, void *param2, void *param3, void *param4)
{
	if (!function->isEqualTo("PDSetPanelEnable"))
		return super::callPlatformFunction(function, wait, param1, param2, param3, param4);

	// Yoga PMIC GPIO4 was already configured by firmware. Change its level
	// only while the other control bytes match the observed output setup.
	const uint8_t sid = 3;
	const uint16_t base = 0x8b40;
	uint8_t control[7];
	IOReturn result = read(sid, base, control, sizeof(control));
	if (result != kIOReturnSuccess)
		return result;
	if (control[0] != 1 || control[1] != 0 || control[2] != 4 ||
	    control[3] != 0 || (control[4] & 0x7f) || control[5] != 2 ||
	    control[6] != 0x80)
		return kIOReturnUnsupported;
	const uint8_t level = param1 ? 0x80 : 0;
	result = write(sid, base + 4, &level, sizeof(level));
	if (result != kIOReturnSuccess)
		return result;
	// The observed PMIC transaction commits the output level and then
	// reasserts peripheral enable. Preserve the inherited enable byte.
	result = write(sid, base + 6, &control[6], sizeof(control[6]));
	if (result != kIOReturnSuccess)
		return result;
	uint8_t actual;
	result = read(sid, base + 4, &actual, sizeof(actual));
	return result == kIOReturnSuccess && actual == level ? kIOReturnSuccess : kIOReturnIOError;
}

enum {
	kAdcSid = 0,
	kAdcBase = 0x9000,
	kAdcReady = 0x45,
	kAdcDone = 0x4a,
	kAdcClear = 0x4b,
	kAdcConfig = 0x4f,
	kAdcRequest = 0x50,
	kAdcData = 0x5c,
	kAdcCommit = 0xe5,
	kCalAbsolute = 0x28,
	kCalRatiometric = 0x18,
	kDieTemp = 0x03,
	kWaitMs = 50,
	kPollMs = 2000,
};

struct ChannelDefault {
	const char *label;
	uint16_t reg;
	bool therm;
	uint32_t preDen;
};

static const ChannelDefault kDefaults[] = {
	{ "pmk8550_die_temp", 0x003, false, 1 },
	{ "pm8550_die_temp", 0x103, false, 1 },
	{ "pm8550ve_2_die_temp", 0x203, false, 1 },
	{ "pmc8380_3_die_temp", 0x303, false, 1 },
	{ "pmc8380_4_die_temp", 0x403, false, 1 },
	{ "pmc8380_5_die_temp", 0x503, false, 1 },
	{ "pmc8380_6_die_temp", 0x603, false, 1 },
	{ "pm8550ve_8_die_temp", 0x803, false, 1 },
	{ "pm8550ve_9_die_temp", 0x903, false, 1 },
	{ "pm8550_therm_2", 0x144, true, 1 },
	{ "pm8550_therm_3", 0x145, true, 1 },
	{ "pm8550_therm_4", 0x146, true, 1 },
	{ "pm8550_therm_5", 0x147, true, 1 },
	{ "pm8550_therm_6", 0x148, true, 1 },
	{ "pm8550_gpio_01", 0x14a, true, 1 },
	{ "pm8550_gpio_02", 0x14b, true, 1 },
	{ "pm8550_vph_pwr", 0x18e, false, 3 },
};

// 100k thermistor on a 100k pull-up, raw code against millidegrees
static const struct { int32_t raw, mc; } kNtc[] = {
	{ 16401, -40000 }, { 16255, -35000 }, { 16056, -30000 }, { 15793, -25000 }, { 15452, -20000 },
	{ 15019, -15000 }, { 14486, -10000 }, { 13845, -5000 }, { 13099, 0 }, { 12257, 5000 },
	{ 11336, 10000 }, { 10361, 15000 }, { 9360, 20000 }, { 8365, 25000 }, { 7402, 30000 },
	{ 6494, 35000 }, { 5657, 40000 }, { 4900, 45000 }, { 4227, 50000 }, { 3635, 55000 },
	{ 3120, 60000 }, { 2676, 65000 }, { 2296, 70000 }, { 1971, 75000 }, { 1694, 80000 },
	{ 1458, 85000 }, { 1258, 90000 }, { 1088, 95000 }, { 943, 100000 }, { 820, 105000 },
	{ 714, 110000 }, { 624, 115000 }, { 547, 120000 }, { 480, 125000 },
};

static int32_t
ntcToMc(int32_t raw)
{
	const unsigned n = sizeof(kNtc) / sizeof(kNtc[0]);

	if (raw >= kNtc[0].raw)
		return kNtc[0].mc;
	for (unsigned i = 1; i < n; i++) {
		if (raw >= kNtc[i].raw)
			return kNtc[i].mc - (raw - kNtc[i].raw) * (kNtc[i].mc - kNtc[i - 1].mc) / (kNtc[i - 1].raw - kNtc[i].raw);
	}
	return kNtc[n - 1].mc;
}

static const uint32_t *
cells(IORegistryEntry *e, const char *name, size_t len)
{
	OSData *d = e != NULL ? OSDynamicCast(OSData, e->getProperty(name)) : NULL;

	return d != NULL && d->getLength() == len ? (const uint32_t *)d->getBytesNoCopy() : NULL;
}

void
PDQcomSPMI::findAdc(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *adc = NULL, *e;
	OSIterator *it = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;
	const uint32_t *r;

	while (it != NULL && adc == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		if (pdCompatHas(OSDynamicCast(OSData, e->getProperty("compatible")), "qcom,spmi-adc5-gen3"))
			adc = e;
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(root);

	fAdcBase = kAdcBase;
	if (adc != NULL && (r = cells(adc, "reg", 8)) != NULL)
		fAdcBase = (uint16_t)r[0];
	if (adc != NULL && (it = adc->getChildIterator(gIODTPlane)) != NULL) {
		while (fNumAdc < kMaxAdcChannels && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
			AdcChannel *c = &fAdc[fNumAdc];
			OSData *label = OSDynamicCast(OSData, e->getProperty("label"));
			const uint32_t *settle = cells(e, "qcom,hw-settle-time", 4);
			const uint32_t *pre = cells(e, "qcom,pre-scaling", 8);

			if ((r = cells(e, "reg", 4)) == NULL || label == NULL)
				continue;
			strlcpy(c->label, (const char *)label->getBytesNoCopy(), label->getLength() + 1 < sizeof(c->label) ? label->getLength() + 1 : sizeof(c->label));
			c->reg = (uint16_t)r[0];
			c->settle = settle != NULL && settle[0] >= 200 ? 2 : 0;
			c->ratiometric = e->getProperty("qcom,ratiometric") != NULL;
			c->preNum = pre != NULL && pre[0] != 0 ? pre[0] : 1;
			c->preDen = pre != NULL ? pre[1] : 1;
			fNumAdc++;
		}
		OSSafeReleaseNULL(it);
	}
	if (fNumAdc != 0) {
		IOLog("PDQcomSPMI: %u adc channels from the device tree\n", fNumAdc);
		return;
	}

	for (unsigned i = 0; i < sizeof(kDefaults) / sizeof(kDefaults[0]); i++) {
		AdcChannel *c = &fAdc[fNumAdc++];

		strlcpy(c->label, kDefaults[i].label, sizeof(c->label));
		c->reg = kDefaults[i].reg;
		c->settle = kDefaults[i].therm ? 2 : 0;
		c->ratiometric = kDefaults[i].therm;
		c->preNum = 1;
		c->preDen = kDefaults[i].preDen;
	}
	IOLog("PDQcomSPMI: %u built-in adc channels\n", fNumAdc);
}

// polls the done flag in 100 us steps, returns the steps taken or -1 after kWaitMs
int
PDQcomSPMI::doneWait(bool set)
{
	uint8_t v;

	for (int i = 0; i < kWaitMs * 10; i++) {
		if (read(kAdcSid, fAdcBase + kAdcDone, &v, 1) == kIOReturnSuccess && ((v & 1) != 0) == set)
			return i;
		IODelay(100);
	}
	return -1;
}

bool
PDQcomSPMI::adcRead(const AdcChannel *c, uint16_t *raw)
{
	uint8_t v = 0, one = 1, zero = 0, data[2];
	uint8_t cfg[7] = { (uint8_t)(c->reg >> 8), 0x80, 0x01, (uint8_t)(c->ratiometric ? kCalRatiometric : kCalAbsolute), 0x80,
	    (uint8_t)c->reg, c->settle };
	int ms;

	for (ms = 0; ms < kWaitMs; ms++) {
		if (read(kAdcSid, fAdcBase + kAdcReady, &v, 1) != kIOReturnSuccess)
			return false;
		if (v & 1)
			break;
		IOSleep(1);
	}
	if (ms == kWaitMs)
		return false;

	// the pmic applies a clear some time after the commit, so wait for done to drop first
	if (doneWait(false) < 0) {
		write(kAdcSid, fAdcBase + kAdcClear, &one, 1);
		write(kAdcSid, fAdcBase + kAdcCommit, &one, 1);
		if (doneWait(false) < 0)
			return false;
	}
	if (write(kAdcSid, fAdcBase + kAdcConfig, cfg, sizeof(cfg)) != kIOReturnSuccess ||
	    write(kAdcSid, fAdcBase + kAdcCommit, &one, 1) != kIOReturnSuccess)
		return false;
	bool ok = doneWait(true) >= 0 && read(kAdcSid, fAdcBase + kAdcData, data, 2) == kIOReturnSuccess;

	write(kAdcSid, fAdcBase + kAdcClear, &one, 1);
	write(kAdcSid, fAdcBase + kAdcRequest, &zero, 1);
	write(kAdcSid, fAdcBase + kAdcCommit, &one, 1);
	if (!ok)
		return false;
	*raw = (uint16_t)(data[0] | (data[1] << 8));
	return true;
}

void
PDQcomSPMI::run(void)
{
	unsigned failures = 0;

	findAdc();
	for (;;) {
		OSDictionary *temps = OSDictionary::withCapacity(fNumAdc), *volts = OSDictionary::withCapacity(2);

		for (unsigned i = 0; i < fNumAdc && temps != NULL && volts != NULL; i++) {
			const AdcChannel *c = &fAdc[i];
			OSNumber *n;
			uint16_t raw;
			int64_t val;

			if (!adcRead(c, &raw)) {
				if (failures++ < 8)
					IOLog("PDQcomSPMI: adc channel 0x%03x (%s) read failed\n", c->reg, c->label);
				continue;
			}
			if (c->ratiometric)
				val = ntcToMc(raw);
			else if ((c->reg & 0xff) == kDieTemp)
				val = ((int64_t)raw * 3360 - 28594000) / 100;
			else
				val = (int64_t)raw * 64876 * c->preDen / (1000 * (int64_t)c->preNum);
			if ((n = OSNumber::withNumber((unsigned long long)val, 32)) == NULL)
				continue;
			if (c->ratiometric || (c->reg & 0xff) == kDieTemp)
				temps->setObject(c->label, n);
			else
				volts->setObject(c->label, n);
			n->release();
		}
		if (temps != NULL)
			setProperty("Temperatures", temps);
		if (volts != NULL)
			setProperty("Voltages", volts);
		OSSafeReleaseNULL(temps);
		OSSafeReleaseNULL(volts);
		IOSleep(kPollMs);
	}
}

static void
runEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomSPMI *>(arg)->run();
}

bool
PDQcomSPMI::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	bool x1e = root != NULL && (pdCompatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    pdCompatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	if ((fLock = IOLockAlloc()) == NULL || !attachArbiter())
		return false;
	registerService();
	if (kernel_thread_start(runEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomSPMI::free(void)
{
	for (unsigned i = 0; i < kRegCount; i++)
		OSSafeReleaseNULL(fMap[i]);
	if (fLock != NULL)
		IOLockFree(fLock);
	super::free();
}
