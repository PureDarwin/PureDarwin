// PDQcomEPSS.cpp - Qualcomm EPSS cpu frequency domains (the X13s's sc8280xp)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// The firmware leaves the cores at a boot level and nothing raised them: CPU-bound work ran
// 6-10x slower than Linux on the same machine (glupload). The register
// layout is OpenBSD's qccpu(4) (sys/dev/fdt/qccpu.c, ISC): per domain a table of performance
// levels at +0x100, one row each, ending at the first row equal to the one before; a row's low 8
// bits times the 19.2 MHz crystal is its frequency, bits 16-18 its core count and bit 30 a source
// field qccpu names but does not use. A level is
// chosen by writing its index to +0x320, once per core (+0x320 + 4 i) when +0x0b0 bit 0 says the
// domain is controlled per core. +0x020's low 8 bits are the level the domain runs at. The EPSS
// firmware sets the voltages; like qccpu this driver does no throttling of its own and leaves the
// dcvsh interrupts alone.
//
// pdepss=0 leaves the firmware's levels, pdepss=2 only logs, otherwise each domain is raised to
// its highest level.

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include "PDQcomEPSS.h"

#define EPSS_ENABLE             0x000
#define EPSS_DOMAIN_STATE       0x020
#define EPSS_DVCS_CTRL          0x0b0
#define  EPSS_DVCS_PER_CORE     0x1
#define EPSS_FREQ_LUT           0x100
#define EPSS_VOLT_LUT           0x200
#define EPSS_PERF_STATE         0x320
#define EPSS_MAX_DOMAINS        3
#define EPSS_MAX_LEVELS         40
#define EPSS_XO_KHZ             19200

struct epss_domain {
	IOMemoryMap *map;
	volatile uint32_t *regs;
	uint64_t phys;
	uint32_t rows[EPSS_MAX_LEVELS];
	int levels;
};

static struct epss_domain sDomains[EPSS_MAX_DOMAINS];
static int sNumDomains;
static thread_call_t sCheckCall;

static inline uint32_t rd(const struct epss_domain *d, uint32_t o) { return d->regs[o / 4]; }
static inline void wr(struct epss_domain *d, uint32_t o, uint32_t v) { d->regs[o / 4] = v; }

static uint32_t row_khz(uint32_t row) { return (row & 0xff) * EPSS_XO_KHZ; }
static uint32_t row_cores(uint32_t row) { return (row >> 16) & 0x7; }
static uint32_t running_khz(const struct epss_domain *d) { return (rd(d, EPSS_DOMAIN_STATE) & 0xff) * EPSS_XO_KHZ; }

// true when a nul-separated compatible list names want
static bool
epss_compat_has(OSData *compat, const char *want)
{
	const char *s = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;
	unsigned int len = compat != NULL ? compat->getLength() : 0;

	for (unsigned int o = 0; s != NULL && o < len; o += strnlen(s + o, len - o) + 1) {
		if (strncmp(s + o, want, len - o) == 0)
			return true;
	}
	return false;
}

// the table, as qccpu_collect_lut reads it
static void
epss_read_levels(struct epss_domain *d, int index)
{
	char line[200];
	int n = 0;

	d->levels = 0;
	for (int i = 0; i < EPSS_MAX_LEVELS; i++) {
		uint32_t row = rd(d, EPSS_FREQ_LUT + i * 4);
		if (i != 0 && row == d->rows[i - 1])
			break;
		d->rows[i] = row;
		d->levels = i + 1;
	}
	IOLog("PDQcomEPSS: domain %d at 0x%llx: enable 0x%x, dvcs 0x%x, %d levels, running %u MHz\n", index,
	    (unsigned long long)d->phys, rd(d, EPSS_ENABLE), rd(d, EPSS_DVCS_CTRL), d->levels,
	    running_khz(d) / 1000);
	for (int i = 0; i < d->levels; i++) {
		n += snprintf(line + n, sizeof(line) - n, " %u%s", row_khz(d->rows[i]) / 1000,
		    (d->rows[i] >> 30) & 1 ? "" : "'");
		if (n > (int)sizeof(line) - 16 || i == d->levels - 1) {
			IOLog("PDQcomEPSS: domain %d levels (MHz, ' source bit 30 clear):%s\n", index, line);
			n = 0;
		}
	}
}

// as qccpu_set_frequency does for one level
static void
epss_set_level(struct epss_domain *d, int level)
{
	uint32_t cores = (rd(d, EPSS_DVCS_CTRL) & EPSS_DVCS_PER_CORE) != 0 ? row_cores(d->rows[level]) : 1;

	if (cores == 0)
		cores = 1;
	for (uint32_t i = 0; i < cores; i++)
		wr(d, EPSS_PERF_STATE + i * 4, (uint32_t)level);
}

static void
epss_check(thread_call_param_t, thread_call_param_t)
{
	for (int i = 0; i < sNumDomains; i++)
		IOLog("PDQcomEPSS: domain %d running %u MHz ten seconds on\n", i, running_khz(&sDomains[i]) / 1000);
}

void
PDQcomEPSS_start(void)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	OSIterator *iter = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;
	IORegistryEntry *entry;
	OSData *reg = NULL;
	uint32_t mode = 1;

	while (reg == NULL && iter != NULL && (entry = (IORegistryEntry *)iter->getNextObject()) != NULL) {
		if (epss_compat_has(OSDynamicCast(OSData, entry->getProperty("compatible")), "qcom,cpufreq-epss"))
			reg = OSDynamicCast(OSData, entry->getProperty("reg"));
	}
	if (reg != NULL)
		reg->retain();
	OSSafeReleaseNULL(iter);
	OSSafeReleaseNULL(root);
	if (reg == NULL)
		return;
	PE_parse_boot_argn("pdepss", &mode, sizeof(mode));
	if (mode == 0) {
		IOLog("PDQcomEPSS: left at the firmware's levels by pdepss=0\n");
		reg->release();
		return;
	}

	// the loader stores each two-cell address and size as one native u64
	const uint64_t *cells = (const uint64_t *)reg->getBytesNoCopy();
	int count = (int)(reg->getLength() / (2 * sizeof(uint64_t)));
	for (int i = 0; i < count && sNumDomains < EPSS_MAX_DOMAINS; i++) {
		struct epss_domain *d = &sDomains[sNumDomains];
		IOMemoryDescriptor *desc = IOMemoryDescriptor::withPhysicalAddress(cells[2 * i], 0x1000, kIODirectionInOut);
		d->map = desc != NULL ? desc->map(kIOMapAnywhere | kIOMapInhibitCache) : NULL;
		OSSafeReleaseNULL(desc);
		if (d->map == NULL) {
			IOLog("PDQcomEPSS: domain %d at 0x%llx cannot be mapped\n", i, (unsigned long long)cells[2 * i]);
			continue;
		}
		d->regs = (volatile uint32_t *)d->map->getVirtualAddress();
		d->phys = cells[2 * i];
		epss_read_levels(d, sNumDomains);
		sNumDomains++;
	}
	reg->release();
	if (mode == 2)
		return;

	for (int i = 0; i < sNumDomains; i++) {
		struct epss_domain *d = &sDomains[i];
		if (d->levels == 0)
			continue;
		epss_set_level(d, d->levels - 1);
		// the firmware moves the domain to the new level on its own; give it up to 10 ms
		uint32_t want = row_khz(d->rows[d->levels - 1]);
		for (int t = 0; t < 100 && running_khz(d) != want; t++)
			IODelay(100);
		IOLog("PDQcomEPSS: domain %d asked for level %d (%u MHz), running %u MHz\n", i, d->levels - 1,
		    want / 1000, running_khz(d) / 1000);
	}
	sCheckCall = thread_call_allocate(epss_check, NULL);
	if (sCheckCall != NULL) {
		uint64_t deadline;
		clock_interval_to_deadline(10, NSEC_PER_SEC, &deadline);
		thread_call_enter_delayed(sCheckCall, deadline);
	}
}
