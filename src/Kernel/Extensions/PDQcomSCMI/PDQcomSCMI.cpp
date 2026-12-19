// PDQcomSCMI.cpp - cpu frequency control over scmi and the cpucp mailbox of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The shared memory transport follows the Arm SCMI specification (DEN0056) and openbsd
// sys/dev/fdt/scmi.c and qccpucp.c (ISC). The addresses and levels follow the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <mach/processor_info.h>
#include <pexpert/pexpert.h>

#include "PDQcomSCMI.h"

extern "C" {
processor_t cpu_to_processor(int cpu);
kern_return_t processor_info(processor_t processor, processor_flavor_t flavor, host_t *host,
    processor_info_t info, mach_msg_type_number_t *count);
unsigned int ml_get_cpu_count(void);
}

#define super IOService
OSDefineMetaClassAndStructors(PDQcomSCMI, IOService);

enum {
	kRxMboxBase = 0x17430000,
	kTxMboxBase = 0x18830000,
	kMboxSize = 0x10000,
	kShmemBase = 0x18b4e000,
	kShmemSize = 0x1000,
	kDoorbell = 0x104,

	kShmStatus = 0x4,
	kShmFlags = 0x10,
	kShmLength = 0x14,
	kShmHeader = 0x18,
	kShmPayload = 0x1c,
	kShmFree = 1,
	kShmError = 2,
	kMaxPayload = 26,

	kBase = 0x10,
	kPerf = 0x13,
	kMsgVersion = 0x0,
	kMsgAttributes = 0x1,
	kBaseVendor = 0x3,
	kBaseImplVersion = 0x5,
	kPerfDomainAttributes = 0x3,
	kPerfDescribeLevels = 0x4,
	kPerfLevelSet = 0x7,
	kPerfLevelGet = 0x8,
	kPerfDescribeFastchannel = 0xb,

	kTickMs = 50,
	kSummaryMs = 30000,
	kLogChanges = 16,
	kUpAbove = 80,
	kDownBelow = 30,
	kUpStep = 2,
	kCapturedDomains = 3,
	kCapturedLevels = 13,

	kHotMc = 95000,
	kCoolMc = 5000,
	kThermalTicks = 1000 / kTickMs,
	kCoolUpTicks = 3,
	kLogCaps = 64,
};

static const uint32_t kCapturedFreq[kCapturedLevels] = {
	710400, 806400, 998400, 1190400, 1440000, 1670400, 1920000,
	2188800, 2515200, 2707200, 2976000, 3206400, 3417600,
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

static inline void
barrier(void)
{
	__asm__ volatile ("dmb sy" ::: "memory");
}

static uint64_t
nowNs(void)
{
	uint64_t abs, ns;

	clock_get_uptime(&abs);
	absolutetime_to_nanoseconds(abs, &ns);
	return ns;
}

volatile uint8_t *
PDQcomSCMI::map(uint64_t phys, uint64_t size, unsigned slot)
{
	IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(phys, size, kIODirectionInOut);

	fMaps[slot] = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
	OSSafeReleaseNULL(md);
	return fMaps[slot] != NULL ? (volatile uint8_t *)fMaps[slot]->getVirtualAddress() : NULL;
}

// The mailbox registers, the doorbell channel and the shared memory come from the device tree
// when it has them, and from the observed values otherwise.
void
PDQcomSCMI::locate(void)
{
	uint64_t shmem = kShmemBase;
	bool mboxDt = false, shmemDt = false, chanDt = false;
	IORegistryEntry *mbox = findCompatible("qcom,x1e80100-cpucp-mbox");
	IORegistryEntry *scmi = findCompatible("arm,scmi");
	const uint32_t *c;

	fRxBase = kRxMboxBase;
	fTxBase = kTxMboxBase;
	fChannel = 0;
	if ((c = cells(mbox, "reg", 32)) != NULL) {
		fRxBase = *(const uint64_t *)&c[0];
		fTxBase = *(const uint64_t *)&c[4];
		mboxDt = true;
	} else if ((c = cells(mbox, "reg", 16)) != NULL) {
		fRxBase = c[0];
		fTxBase = c[2];
		mboxDt = true;
	}
	if ((c = cells(scmi, "mboxes", 16)) != NULL && c[1] < 3) {
		fChannel = c[1];
		chanDt = true;
	}
	if ((c = cells(scmi, "shmem", 8)) != NULL) {
		IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *e;
		OSIterator *it = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;

		while (it != NULL && !shmemDt && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
			const uint32_t *off = cells(e, "reg", 8), *pr;
			IORegistryEntry *parent = e->getParentEntry(gIODTPlane);

			if (off == NULL || phandleOf(e) != c[0] || !compatHas(OSDynamicCast(OSData, e->getProperty("compatible")), "arm,scmi-shmem"))
				continue;
			if ((pr = cells(parent, "reg", 16)) != NULL) {
				shmem = *(const uint64_t *)&pr[0] + off[0];
				shmemDt = true;
			} else if ((pr = cells(parent, "reg", 8)) != NULL) {
				shmem = (uint64_t)pr[0] + off[0];
				shmemDt = true;
			}
		}
		OSSafeReleaseNULL(it);
		OSSafeReleaseNULL(root);
	}
	OSSafeReleaseNULL(mbox);
	OSSafeReleaseNULL(scmi);
	IOLog("PDQcomSCMI: mailbox rx 0x%llx tx 0x%llx (%s), doorbell channel %u (%s), shmem 0x%llx (%s)\n", fRxBase, fTxBase,
	    mboxDt ? "device tree" : "captured", fChannel, chanDt ? "device tree" : "captured", shmem,
	    shmemDt ? "device tree" : "captured");

	fRx = map(fRxBase, kMboxSize, 0);
	fTx = map(fTxBase, kMboxSize, 1);
	fShmem = map(shmem & ~0xfffULL, kShmemSize, 2);
	if (fShmem != NULL)
		fShmem += shmem & 0xfff;
}

// One command in the transmit shared memory. The reply is the status word and then nOut words at most.
bool
PDQcomSCMI::command(uint32_t proto, uint32_t msg, const uint32_t *in, uint32_t nIn, uint32_t *out, uint32_t nOut)
{
	volatile uint32_t *shm = (volatile uint32_t *)fShmem;
	uint32_t len, i, spins;
	int32_t status;

	for (spins = 0; !(shm[kShmStatus / 4] & kShmFree); spins++) {
		if (spins > 3000)
			return false;
		IODelay(10);
	}
	shm[kShmStatus / 4] = 0;
	shm[kShmFlags / 4] = 0;
	shm[kShmLength / 4] = 4 + 4 * nIn;
	shm[kShmHeader / 4] = msg | proto << 10 | (++fToken & 0x3ff) << 18;
	for (i = 0; i < nIn; i++)
		shm[kShmPayload / 4 + i] = in[i];
	barrier();
	*(volatile uint32_t *)(fTx + kDoorbell + 8 * fChannel) = 0;

	for (spins = 0; !(shm[kShmStatus / 4] & (kShmFree | kShmError)); spins++) {
		if (spins > 3000)
			return false;
		IODelay(10);
	}
	barrier();
	if (shm[kShmStatus / 4] & kShmError)
		return false;
	status = (int32_t)shm[kShmPayload / 4];
	if (status != 0) {
		IOLog("PDQcomSCMI: protocol 0x%x message 0x%x failed with status %d\n", proto, msg, status);
		return false;
	}
	len = shm[kShmLength / 4];
	for (i = 0; i < nOut && 4 + 4 * (i + 1) < len; i++)
		out[i] = shm[kShmPayload / 4 + 1 + i];
	for (; i < nOut; i++)
		out[i] = 0;
	return true;
}

void
PDQcomSCMI::useCaptured(void)
{
	fNumDomains = kCapturedDomains;
	for (unsigned d = 0; d < kCapturedDomains; d++) {
		fDom[d].nLevels = kCapturedLevels;
		memcpy(fDom[d].freq, kCapturedFreq, sizeof(kCapturedFreq));
		fDom[d].getAddr = 0x17430118 + 8 * d;
		fDom[d].setAddr = 0x18830154 + 8 * d;
	}
}

bool
PDQcomSCMI::discover(void)
{
	uint32_t r[kMaxPayload], in[2], nDomains, diffs = 0;
	char name[17];

	if (!command(kBase, kMsgVersion, NULL, 0, r, 1))
		return false;
	IOLog("PDQcomSCMI: base protocol version 0x%x\n", r[0]);
	if (r[0] != 0x20000)
		diffs++;
	if (command(kBase, kBaseVendor, NULL, 0, r, 4)) {
		memcpy(name, r, 16);
		name[16] = '\0';
		IOLog("PDQcomSCMI: vendor \"%s\"\n", name);
		if (strcmp(name, "Qualcomm") != 0)
			diffs++;
	}
	if (command(kBase, kBaseImplVersion, NULL, 0, r, 1)) {
		IOLog("PDQcomSCMI: implementation version 0x%x\n", r[0]);
		if (r[0] != 0x20000)
			diffs++;
	}
	if (!command(kPerf, kMsgVersion, NULL, 0, r, 1))
		return false;
	IOLog("PDQcomSCMI: perf protocol version 0x%x\n", r[0]);
	if (r[0] != 0x40000)
		diffs++;
	if (!command(kPerf, kMsgAttributes, NULL, 0, r, 1))
		return false;
	nDomains = r[0] & 0xffff;
	IOLog("PDQcomSCMI: perf domains %u\n", nDomains);
	if (nDomains != kCapturedDomains)
		diffs++;
	if (nDomains == 0 || nDomains > kMaxDomains)
		return false;

	for (uint32_t d = 0; d < nDomains; d++) {
		Domain *dom = &fDom[d];
		uint32_t have = 0, total = 0;

		in[0] = d;
		if (!command(kPerf, kPerfDomainAttributes, in, 1, r, 8))
			return false;
		memcpy(name, &r[4], 16);
		name[16] = 0;
		IOLog("PDQcomSCMI: domain %u \"%s\" flags 0x%x sustained %u kHz level %u\n", d, name, r[0], r[2], r[3]);
		if (r[0] != 0x6a000000 || r[2] != 3417600 || r[3] != 12)
			diffs++;

		do {
			uint32_t e[kMaxPayload], n;

			in[0] = d;
			in[1] = have;
			if (!command(kPerf, kPerfDescribeLevels, in, 2, e, kMaxPayload))
				return false;
			n = e[0] & 0xfff;
			total = have + n + (e[0] >> 16);
			IOLog("PDQcomSCMI: domain %u levels from %u: returned %u, remaining %u\n", d, have, n, e[0] >> 16);
			if (n == 0 || total > kMaxLevels || 1 + 5 * n > kMaxPayload)
				return false;
			for (uint32_t i = 0; i < n && have + i < kMaxLevels; i++)
				dom->freq[have + i] = e[1 + 5 * i + 3];
			have += n;
		} while (have < total);
		dom->nLevels = total;
		for (uint32_t i = 0; i < total; i++) {
			if (total != kCapturedLevels || dom->freq[i] != kCapturedFreq[i]) {
				diffs++;
				break;
			}
		}
		IOLog("PDQcomSCMI: domain %u has %u levels, %u to %u kHz\n", d, total, dom->freq[0], dom->freq[total - 1]);

		for (unsigned k = 0; k < 2; k++) {
			in[0] = d;
			in[1] = k == 0 ? kPerfLevelGet : kPerfLevelSet;
			if (!command(kPerf, kPerfDescribeFastchannel, in, 2, r, 5)) {
				IOLog("PDQcomSCMI: domain %u has no fast channel for message 0x%x\n", d, in[1]);
				diffs++;
				continue;
			}
			uint64_t addr = r[2] | (uint64_t)r[3] << 32;
			uint64_t want = k == 0 ? 0x17430118 + 8 * d : 0x18830154 + 8 * d;

			IOLog("PDQcomSCMI: domain %u fast channel %s 0x%llx size %u attributes 0x%x\n", d, k == 0 ? "level get" : "level set",
			    addr, r[4], r[0]);
			if (addr != want || r[4] != 4 || (r[0] & 1))
				diffs++;
			(k == 0 ? dom->getAddr : dom->setAddr) = addr;
		}
	}
	fNumDomains = nDomains;
	if (diffs != 0)
		IOLog("PDQcomSCMI: discovery differs from the captured values in %u places\n", diffs);
	else
		IOLog("PDQcomSCMI: discovery matches the captured values\n");
	return true;
}

volatile uint32_t *
PDQcomSCMI::fast(uint64_t phys)
{
	if (phys >= fRxBase && phys + 4 <= fRxBase + kMboxSize)
		return (volatile uint32_t *)(fRx + (phys - fRxBase));
	if (phys >= fTxBase && phys + 4 <= fTxBase + kMboxSize)
		return (volatile uint32_t *)(fTx + (phys - fTxBase));
	return NULL;
}

void
PDQcomSCMI::sample(Sample *s)
{
	unsigned n = ml_get_cpu_count();

	s->ns = nowNs();
	for (unsigned i = 0; i < kMaxCpus; i++) {
		processor_cpu_load_info_data_t li;
		mach_msg_type_number_t count = PROCESSOR_CPU_LOAD_INFO_COUNT;
		host_t host;
		processor_t p = i < n ? cpu_to_processor(i) : NULL;

		s->busy[i] = s->total[i] = 0;
		if (p == NULL || processor_info(p, PROCESSOR_CPU_LOAD_INFO, &host, (processor_info_t)&li, &count) != KERN_SUCCESS)
			continue;
		s->busy[i] = li.cpu_ticks[CPU_STATE_USER] + li.cpu_ticks[CPU_STATE_SYSTEM];
		s->total[i] = s->busy[i] + li.cpu_ticks[CPU_STATE_IDLE];
	}
}

void
PDQcomSCMI::setLevel(unsigned d, int level)
{
	*fDom[d].set = (uint32_t)level;
	barrier();
	fDom[d].cur = level;
}

void
PDQcomSCMI::summary(void)
{
	for (unsigned d = 0; d < fNumDomains; d++) {
		Domain *dom = &fDom[d];
		uint32_t act = *dom->get;
		char line[256];
		size_t used = 0;

		for (unsigned l = 0; l < dom->nLevels && used < sizeof(line) - 24; l++) {
			if (dom->timeNs[l] != 0)
				used += snprintf(line + used, sizeof(line) - used, " L%u %llu ms", l, dom->timeNs[l] / 1000000);
		}
		line[used] = '\0';
		IOLog("PDQcomSCMI: domain %u now level %u target %d, time per level:%s\n", d, act, dom->cur, line);
	}
}

// Domain d is cluster d, measured by the tsens zones named cpu<d>-*. At the hot point the cap drops
// one level each second, and below it by kCoolMc the cap climbs one level every kCoolUpTicks seconds.
void
PDQcomSCMI::thermal(void)
{
	static unsigned logged;
	OSDictionary *temps;
	OSCollectionIterator *it;
	int32_t hot[kMaxDomains];
	const OSSymbol *key;

	if (fTsens == NULL) {
		OSDictionary *match = IOService::serviceMatching("PDQcomTsens");

		fTsens = match != NULL ? IOService::copyMatchingService(match) : NULL;
		OSSafeReleaseNULL(match);
		if (fTsens == NULL)
			return;
	}
	temps = OSDynamicCast(OSDictionary, fTsens->copyProperty("Temperatures"));
	it = temps != NULL ? OSCollectionIterator::withCollection(temps) : NULL;
	for (unsigned d = 0; d < kMaxDomains; d++)
		hot[d] = INT32_MIN;
	while (it != NULL && (key = OSDynamicCast(OSSymbol, it->getNextObject())) != NULL) {
		const char *name = key->getCStringNoCopy();
		OSNumber *mc = OSDynamicCast(OSNumber, temps->getObject(key));
		unsigned d = (unsigned)(name[3] - '0');

		if (mc != NULL && strncmp(name, "cpu", 3) == 0 && d < fNumDomains && name[4] == '-' &&
		    (int32_t)mc->unsigned32BitValue() > hot[d])
			hot[d] = (int32_t)mc->unsigned32BitValue();
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(temps);

	for (unsigned d = 0; d < fNumDomains; d++) {
		Domain *dom = &fDom[d];
		int cap = dom->cap;

		if (hot[d] == INT32_MIN)
			continue;
		if (hot[d] >= fHotMc) {
			dom->coolTicks = 0;
			if (cap > 0)
				cap--;
		} else if (hot[d] < fHotMc - kCoolMc && cap < (int)dom->nLevels - 1 && ++dom->coolTicks >= kCoolUpTicks) {
			dom->coolTicks = 0;
			cap++;
		}
		if (cap != dom->cap) {
			if (logged++ < kLogCaps)
				IOLog("PDQcomSCMI: domain %u at %d mC, level cap %d -> %d (%u kHz)\n", d, hot[d], dom->cap, cap, dom->freq[cap]);
			dom->cap = cap;
			if (dom->cur > cap)
				setLevel(d, cap);
		}
	}
}

void
PDQcomSCMI::run(void)
{
	uint32_t changes = 0;
	bool haveFast = true;
	Sample ring[kWindow + 1];
	uint64_t n = 0, nextSummary;
	bool mailbox = false;
	OSDictionary *adsp = IOService::resourceMatching("PDQcomADSP");
	IOService *res;

	// keep the cpucp mailbox quiet while the adsp boots
	res = adsp != NULL ? IOService::waitForMatchingService(adsp, 60ULL * NSEC_PER_SEC) : NULL;
	IOLog("PDQcomSCMI: %s\n", res != NULL ? "the adsp boot is done" : "no adsp boot after 60 s, starting anyway");
	OSSafeReleaseNULL(res);
	OSSafeReleaseNULL(adsp);

	locate();
	if (fRx == NULL || fTx == NULL) {
		IOLog("PDQcomSCMI: cannot map the mailbox registers, stopping\n");
		goto done;
	}
	if (fShmem != NULL)
		mailbox = discover();
	if (!mailbox) {
		IOLog("PDQcomSCMI: no scmi answer over the mailbox, using the captured fast channels and levels\n");
		useCaptured();
	}

	for (unsigned d = 0; d < fNumDomains; d++) {
		fDom[d].get = fast(fDom[d].getAddr);
		fDom[d].set = fast(fDom[d].setAddr);
		if (fDom[d].get == NULL || fDom[d].set == NULL) {
			IOLog("PDQcomSCMI: domain %u fast channel is outside the mapped mailbox registers, stopping\n", d);
			haveFast = false;
		}
	}
	if (!haveFast)
		goto done;

	for (unsigned d = 0; d < fNumDomains; d++) {
		uint32_t lvl = *fDom[d].get;

		fDom[d].cur = lvl < fDom[d].nLevels ? (int)lvl : -1;
		fDom[d].cap = (int)fDom[d].nLevels - 1;
		if (lvl < fDom[d].nLevels)
			IOLog("PDQcomSCMI: domain %u starts at level %u (%u kHz)\n", d, lvl, fDom[d].freq[lvl]);
		else
			IOLog("PDQcomSCMI: domain %u starts at unknown level value 0x%x\n", d, lvl);
	}

	if (!PE_parse_boot_argn("pdscmihot", &fHotMc, sizeof(fHotMc)) || fHotMc <= 0)
		fHotMc = kHotMc;
	else
		fHotMc *= 1000;
	IOLog("PDQcomSCMI: governor on, %u ms tick, cpu clusters capped from %d C\n", kTickMs, fHotMc / 1000);

	sample(&ring[0]);
	n = 1;
	nextSummary = nowNs() + (uint64_t)kSummaryMs * 1000000;
	for (;;) {
		Sample *cur, *old;
		uint32_t back = n > kWindow ? kWindow : (uint32_t)n;

		IOSleep(kTickMs);
		cur = &ring[n % (kWindow + 1)];
		old = &ring[(n - back) % (kWindow + 1)];
		sample(cur);
		n++;
		if (n % kThermalTicks == 0)
			thermal();

		for (unsigned d = 0; d < fNumDomains; d++) {
			Domain *dom = &fDom[d];
			uint32_t act = *dom->get, load = 0;
			int next = dom->cur;

			if (act < dom->nLevels)
				dom->timeNs[act] += cur->ns - ring[(n - 2) % (kWindow + 1)].ns;
			for (unsigned c = d * kCpusPerDomain; c < (d + 1) * kCpusPerDomain && c < kMaxCpus; c++) {
				uint32_t total = cur->total[c] - old->total[c], busy = cur->busy[c] - old->busy[c];

				if (total != 0 && busy * 100 / total > load)
					load = busy * 100 / total;
			}
			if (dom->cur < 0)
				next = (int)dom->nLevels - 1;
			else if (load > kUpAbove)
				next = dom->cur + kUpStep;
			else if (load < kDownBelow)
				next = dom->cur - 1;
			if (next < 0)
				next = 0;
			if (next >= (int)dom->nLevels)
				next = (int)dom->nLevels - 1;
			if (next > dom->cap)
				next = dom->cap;
			if (next != dom->cur) {
				if (changes++ < kLogChanges)
					IOLog("PDQcomSCMI: domain %u level %d -> %d (%u kHz) at load %u%%\n", d, dom->cur, next, dom->freq[next], load);
				setLevel(d, next);
			}
		}
		if (cur->ns >= nextSummary) {
			nextSummary += (uint64_t)kSummaryMs * 1000000;
			summary();
		}
	}
done:
	IOLog("PDQcomSCMI: thread ended\n");
	thread_terminate(current_thread());
}

static void
runEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomSCMI *>(arg)->run();
}

bool
PDQcomSCMI::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	// the platform expert can replace the root compatible, the board's own list stays in pd,board-compatible
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	if (kernel_thread_start(runEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomSCMI::free(void)
{
	OSSafeReleaseNULL(fTsens);
	for (unsigned i = 0; i < 3; i++)
		OSSafeReleaseNULL(fMaps[i]);
	super::free();
}
