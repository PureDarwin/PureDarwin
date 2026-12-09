// PDSun50iWatchdog.cpp - allwinner h616 watchdog test harness
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// allwinner watchdog as a test harness, pdwdt=<seconds> keeps feeding it until the deadline
// then lets the soc reset, a hang or panic stops the feeding early. pdwdthang=1 feeds it with
// no deadline, so only a hang or panic resets the board. it also resets the board when psci
// cannot

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <pexpert/pexpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOMessage.h>
#include "PDSun50iWatchdog.h"

#define SUN50I_WDT_PHYS		0x030090a0ULL
#define WDT_CTRL_RESTART	((0xa57U << 1) | 1U)
#define WDT_CFG_SYSTEM_RESET	1U
#define WDT_MODE_16S		((11U << 4) | 1U)
#define WDT_MODE_HALF_S		1U
#define WDT_MODE_2S		((2U << 4) | 1U)
#define WDT_FEED_MS		4000

// where the control, config and mode registers sit, and the key config and mode writes carry
struct PDWdtLayout {
	uint32_t ctrl, cfg, mode, key;
};

// h616/h618 (not a733): config and mode at 0x14 and 0x18 with no key, read back in the board firmware as
// cfg 0x14 = 1 and output config 0x1c = 0xa, their reset values
static const PDWdtLayout kH616Layout = { 0x10, 0x14, 0x18, 0 };
// the a733's wdt, user manual v1.00 section 8.3.6 (p. 378-380): WDT_CTRL_REG 0x0c with restart in bit 0 and key 0xa57 in
// bits 12:1, WDT_CFG_REG 0x10 (1:0 = 01 resets the whole system) and WDT_MODE_REG 0x14 (7:4 interval, 0 = 0.5 s,
// 1011 = 16 s, bit 0 enable), the last two taking writes only with key 0x16aa in bits 31:16. also read back on the board.
// the clock select is WDT_CFG_REG bit 8 (0 = RTC_32K, the reset value, 1 = DCXO/750): the cfg writes leave it 0, and the
// interval table counts 32k cycles per second either way. pdwdt=120 reset the board after about 120 s on 2026-12-05
static const PDWdtLayout kV103Layout = { 0x0c, 0x10, 0x14, 0x16aa0000U };

static IOMemoryMap *gWdtMap;
static volatile uint8_t *gWdt;
static const PDWdtLayout *gWdtLayout = &kH616Layout;
static thread_call_t gWdtCall;
static uint64_t gWdtDeadline;
static bool gWdtHang;

static inline void
wdt_wr(uint32_t off, uint32_t val)
{
	*(volatile uint32_t *)(gWdt + off) = val;
	__asm__ volatile ("dsb sy" ::: "memory");
}

// a watchdog reset may not reach every bus master, so drivers marked pd-quiesce stop their dma
// first, as for a restart. pdnoquiesce=1 skips it, to see what a reset leaves running
static void
wdt_quiesce_drivers(void)
{
	const OSSymbol *key = OSSymbol::withCString("pd-quiesce");
	OSDictionary *match = key != NULL ? IOService::propertyMatching(key, kOSBooleanTrue) : NULL;
	OSIterator *iter = match != NULL ? IOService::getMatchingServices(match) : NULL;
	IOService *svc;
	uint32_t skip = 0, n = 0;

	if (PE_parse_boot_argn("pdnoquiesce", &skip, sizeof(skip)) && skip != 0) {
		IOLog("PDSun50iWatchdog: deadline, quiesce skipped by pdnoquiesce\n");
	} else {
		while (iter != NULL && (svc = OSDynamicCast(IOService, iter->getNextObject())) != NULL) {
			svc->message(kIOMessageSystemWillRestart, NULL, NULL);
			n++;
		}
		IOLog("PDSun50iWatchdog: deadline, %u drivers quiesced, reset in 16 s\n", n);
	}
	OSSafeReleaseNULL(iter);
	OSSafeReleaseNULL(match);
	OSSafeReleaseNULL(key);
}

static void
wdt_feed(thread_call_param_t, thread_call_param_t)
{
	uint64_t next;

	// past the deadline the feeding stops and the watchdog resets the board 16s later
	if (!gWdtHang && mach_absolute_time() >= gWdtDeadline) {
		wdt_quiesce_drivers();
		return;
	}
	wdt_wr(gWdtLayout->ctrl, WDT_CTRL_RESTART);
	clock_interval_to_deadline(WDT_FEED_MS, kMillisecondScale, &next);
	thread_call_enter_delayed(gWdtCall, next);
}

static bool
wdt_map(uint64_t phys, const PDWdtLayout *layout)
{
	IOMemoryDescriptor *desc;

	if (gWdt != NULL)
		return true;
	desc = IOMemoryDescriptor::withPhysicalAddress(phys & ~0xfffULL,
	    0x1000, kIODirectionOutIn);
	if (desc == NULL)
		return false;
	gWdtMap = desc->map(kIOMapAnywhere | kIOMapInhibitCache);
	desc->release();
	if (gWdtMap == NULL)
		return false;
	gWdtLayout = layout;
	gWdt = (volatile uint8_t *)gWdtMap->getVirtualAddress() + (phys & 0xfffULL);
	return true;
}

static void
wdt_start(uint64_t phys, const PDWdtLayout *layout)
{
	uint32_t secs = 0, hang = 0;

	// mapped on every boot, for the reset fallback
	if (!wdt_map(phys, layout))
		return;
	PE_parse_boot_argn("pdwdthang", &hang, sizeof(hang));
	gWdtHang = hang != 0;
	if (!gWdtHang && (!PE_parse_boot_argn("pdwdt", &secs, sizeof(secs)) || secs == 0))
		return;

	gWdtCall = thread_call_allocate(wdt_feed, NULL);
	if (gWdtCall == NULL)
		return;
	clock_interval_to_deadline(secs, kSecondScale, &gWdtDeadline);

	wdt_wr(layout->cfg, layout->key | WDT_CFG_SYSTEM_RESET);
	wdt_wr(layout->mode, layout->key | WDT_MODE_16S);
	wdt_wr(layout->ctrl, WDT_CTRL_RESTART);
	if (gWdtHang)
		IOLog("PDSun50iWatchdog: armed at 0x%llx, resets the board 16 s into a hang\n",
		    (unsigned long long)phys);
	else
		IOLog("PDSun50iWatchdog: armed at 0x%llx, fed for %u s\n", (unsigned long long)phys, secs);
	wdt_feed(NULL, NULL);
}

// the shortest interval, then wait for it. returns only when no watchdog was found
void
PDSun50iWatchdog_reset(void)
{
	if (gWdt == NULL)
		return;
	wdt_wr(gWdtLayout->cfg, gWdtLayout->key | WDT_CFG_SYSTEM_RESET);
	wdt_wr(gWdtLayout->mode, gWdtLayout->key | WDT_MODE_HALF_S);
	wdt_wr(gWdtLayout->ctrl, WDT_CTRL_RESTART);
	for (;;)
		__asm__ volatile ("wfe");
}

// a 2 s interval armed before psci, so firmware that never returns still resets the board
void
PDSun50iWatchdog_arm(void)
{
	if (gWdt == NULL)
		return;
	wdt_wr(gWdtLayout->cfg, gWdtLayout->key | WDT_CFG_SYSTEM_RESET);
	wdt_wr(gWdtLayout->mode, gWdtLayout->key | WDT_MODE_2S);
	wdt_wr(gWdtLayout->ctrl, WDT_CTRL_RESTART);
}

void
PDSun50iWatchdog_start(void)
{
	wdt_start(SUN50I_WDT_PHYS, &kH616Layout);
}

// true when a nul-separated compatible list names want
static bool
wdt_compat_has(OSData *compat, const char *want)
{
	const char *s = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;
	unsigned int len = compat != NULL ? compat->getLength() : 0;

	for (unsigned int o = 0; s != NULL && o < len; o += strnlen(s + o, len - o) + 1) {
		if (strncmp(s + o, want, len - o) == 0)
			return true;
	}
	return false;
}

// a board described by its own tree: the watchdog is whichever node says wdt-v103, or the
// h616's, whose reg is a 32-bit cell
void
PDSun50iWatchdog_startFromDeviceTree(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	OSIterator *iter = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;
	IORegistryEntry *entry;
	uint64_t phys = 0;
	const PDWdtLayout *layout = &kV103Layout;

	while (phys == 0 && iter != NULL && (entry = (IORegistryEntry *)iter->getNextObject()) != NULL) {
		OSData *reg = OSDynamicCast(OSData, entry->getProperty("reg"));
		OSData *compat = OSDynamicCast(OSData, entry->getProperty("compatible"));
		if (wdt_compat_has(compat, "allwinner,sun50i-h616-wdt")) {
			if (reg != NULL && reg->getLength() >= sizeof(uint32_t)) {
				// the loader may have stored the cell in host order already
				uint32_t cell = *(const uint32_t *)reg->getBytesNoCopy();
				phys = (cell & 3) == 0 && cell < 0x10000000U ? cell : OSSwapInt32(cell);
				layout = &kH616Layout;
			}
			continue;
		}
		if (!wdt_compat_has(compat, "allwinner,wdt-v103"))
			continue;
		if (reg != NULL && reg->getLength() >= sizeof(uint64_t))
			phys = *(const uint64_t *)reg->getBytesNoCopy();
	}
	OSSafeReleaseNULL(iter);
	OSSafeReleaseNULL(root);
	if (phys != 0)
		wdt_start(phys, layout);
}
