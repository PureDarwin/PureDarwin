// PDQcomIrisSc8280xp.cpp - sc8280xp backend: resources, start, suspend and restart (spec 1, 6.7.1, 7, 8)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <stdarg.h>

#include "PDQcomIrisSc8280xp.h"

OSDefineMetaClassAndStructors(IrisSc8280xp, IrisBackend);

IrisBackend *
IrisSc8280xp::make(void)
{
	IrisSc8280xp *me = OSTypeAlloc(IrisSc8280xp);

	if (me != NULL && !me->init()) {
		me->release();
		me = NULL;
	}
	return me;
}

// one line to the core's report and the kernel log, held back while the core defers its lines
void
IrisSc8280xp::say(const char *fmt, ...)
{
	char line[1200];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	fCore->say("%s", line);
}

bool
IrisSc8280xp::attach(PDQcomIris *core, IOService *provider)
{
	fCore = core;
	fProvider = provider;
	fPacket = (uint32_t *)IOMallocData(kScMaxPacketWords * sizeof(uint32_t));
	if (fPacket == NULL)
		return false;
	fQueuesFresh = true;
	fCur = &fS;
	return true;
}

void
IrisSc8280xp::detach(void)
{
	fCore->freeBuf(&fQueue);
	fCore->freeBuf(&fSide);
	fCodec = fCc = fGcc = NULL;
	OSSafeReleaseNULL(fGccMap);
	OSSafeReleaseNULL(fCodecMap);
	OSSafeReleaseNULL(fCcMap);
	if (fPacket != NULL)
		IOFreeData(fPacket, kScMaxPacketWords * sizeof(uint32_t));
	fPacket = NULL;
}

// the codec's registers, the video clock controller, the global clock controller's page and
// the reserved region, all from the device tree. Mapping reads no register. (spec 1)
bool
IrisSc8280xp::prepare(void)
{
	uint64_t base = 0, size = 0;

	if (fCodec != NULL && fCc != NULL && fGcc != NULL)
		return true;

	if (fCodecMap == NULL)
		fCodecMap = fProvider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
	if (fCodecMap == NULL || fCodecMap->getLength() < 0x100000) {
		say("the video-codec node has no 0x100000 register window");
		return false;
	}

	IORegistryEntry *cc = irisFindNode("qcom,sc8280xp-videocc", 0);
	bool ok = irisNodeReg(cc, &base, &size) && size >= 0x10000;
	OSSafeReleaseNULL(cc);
	if (!ok) {
		say("no clock-controller@abf0000 (qcom,sc8280xp-videocc) in the device tree: is board.dtb the one with the video nodes?");
		return false;
	}
	if (base != 0x0abf0000)
		say("the video clock controller is at 0x%llx, the spec has 0x0abf0000", base);
	if (fCcMap == NULL)
		fCcMap = irisMapPhys(base, 0x10000);

	// spec 2.2 step 6: GCC_VIDEO_AXI0_CLK is register 0x00128010, 0x28010 into the global clock
	// controller at 0x00100000. The tree's only other user of that controller keeps its window private
	// to PDDRMmsm (pd_msm_gpucc8280.c), so the one page with this register is mapped here
	IORegistryEntry *gcc = irisFindNode("qcom,gcc-sc8280xp", 0);
	ok = irisNodeReg(gcc, &base, &size) && size >= 0x29000;
	OSSafeReleaseNULL(gcc);
	if (!ok) {
		say("no global clock controller (qcom,gcc-sc8280xp) in the device tree");
		return false;
	}
	if (base != 0x00100000)
		say("the global clock controller is at 0x%llx, the spec's 0x00128010 assumes 0x00100000", base);
	if (fGccMap == NULL)
		fGccMap = irisMapPhys(base + 0x28000, 0x1000);

	OSData *mr = OSDynamicCast(OSData, fProvider->getProperty("memory-region"));
	IORegistryEntry *mem = mr != NULL && mr->getLength() >= 4 ? irisFindNode(NULL, *(const uint32_t *)mr->getBytesNoCopy()) : NULL;
	ok = irisNodeReg(mem, &fFwPhys, &fFwSize);
	OSSafeReleaseNULL(mem);
	if (!ok || fFwSize == 0 || fFwSize > 0x1000000 || (fFwPhys & 0xfff) != 0) {
		say("the video-codec node names no usable memory-region");
		return false;
	}
	if (fFwPhys != 0x86700000 || fFwSize != 0x500000)
		say("the firmware region is 0x%llx+0x%llx, the spec has 0x86700000+0x500000", fFwPhys, fFwSize);

	OSData *io = OSDynamicCast(OSData, fProvider->getProperty("iommus"));
	if (io != NULL && io->getLength() == 12) {
		const uint32_t *cells = (const uint32_t *)io->getBytesNoCopy();

		if (cells[1] != 0x2a00 || cells[2] != 0x400)
			say("stream id 0x%x mask 0x%x, the spec has 0x2a00 and 0x400", cells[1], cells[2]);
	}

	if (fCcMap == NULL || fGccMap == NULL) {
		say("cannot map the clock controllers");
		return false;
	}
	fCodec = (volatile uint8_t *)fCodecMap->getVirtualAddress();
	fCc = (volatile uint8_t *)fCcMap->getVirtualAddress();
	fGcc = (volatile uint8_t *)fGccMap->getVirtualAddress();
	return true;
}

bool
IrisSc8280xp::running(void)
{
	return fFwRunning;
}

// the firmware running and answering, from whatever state the hardware is in: the first use after
// boot loads the image (spec 2 to 5.1), later ones resume it (spec 7) in one unbroken sequence. The
// queue memory and side page are mapped where spec 4.1 has them
bool
IrisSc8280xp::start(bool freshRoute)
{
	bool ok;

	if (!freshRoute && fFwRunning && fCodecOn)
		return true;
	if (freshRoute)
		fQueueMapped = false;
	if (!queuesCreate())
		return false;
	if (!fQueueMapped) {
		if (!fCore->smmuMap(fQueue.iova, fQueue.phys, fQueue.alloc) || !fCore->smmuMap(fSide.iova, fSide.phys, fSide.alloc)) {
			say("decoder: could not map the queue memory");
			return false;
		}
		fQueueMapped = true;
	}
	bzero(&fS, sizeof(fS));
	fCur = &fS;
	fIrqCount = fIrqOdd = 0;
	clock_get_uptime(&fLogStartNs);
	absolutetime_to_nanoseconds(fLogStartNs, &fLogStartNs);

	bool resume = fFwLoaded;
	if (fFwSuspect)
		say("decoder: RECOVERY: restart step 4: power-up in full and the load of section 3 from 0x42000201, queues at 0x%08x on fresh pages (0x%llx)",
		    fQueue.iova, fQueue.phys);
	if (fQueuesFresh) {
		queuesInit();
		fQueuesFresh = false;
		fFwBooted = false;
	}
	if (!resume) {
		say("decoder: %s, loading the firmware", fFwSuspect ? "restart" : "first use this boot");
		ok = powerUp();
		for (uint32_t part = 0; ok && part < 4; part++)
			ok = fwStage(part);
		fwFree();
		fFwBooted = false;
		ok = ok && bootHandshake(false);
	} else {
		// spec 7, 14.17: nothing is logged between the first power-up step and 0x0aaa0058
		fCore->deferSay(true);
		ok = powerUp();
		if (!ok)
			fCore->deferSay(false);
		ok = ok && bootHandshake(true);
		fCore->deferSay(false);
	}
	ok = ok && systemStart(!fFwBooted);
	if (!ok) {
		say("decoder: the firmware did not come up%s", fFwSuspect ? " after the restart" : "");
		fCore->startFailed();
	} else if (fFwSuspect) {
		say("decoder: RECOVERY: restart step 5: the firmware answers system init again. restart complete");
		fFwSuspect = false;
	}
	return ok;
}

// spec 8: no session for the idle period. A firmware that does not get ready for power collapse is
// restarted instead (spec 6.7.1): a resume keeps the queue indices (spec 4.3.3), and resuming one
// with fresh queues was never observed, while a restart starts them from 0 as observed
void
IrisSc8280xp::suspend(void)
{
	if (fFwRunning) {
		bool ok = suspendHandshake();

		fCore->smmuFaultAt("after the power collapse handshake");
		if (!ok) {
			say("suspend: the power collapse handshake failed, restarting the firmware instead");
			restart();
			return;
		}
	}
	fCore->stopInterrupt();
	fFwRunning = false;
	if (fFwActive)
		firmwareState(0);
	powerDown();
	fCore->smmuFaultAt("after power-down");
}

// spec 6.7.1, the test equipment's restart after a firmware failure: the shutdown call, the register
// half of the power-down (no power collapse command, no 0x4200010a(0, 0): the firmware is asked
// nothing), and the queue memory and side page on fresh pages at the same addresses. The rest, the
// whole power-up and the load of section 3 as at a first boot, is done by start when the next
// session opens. Used for every failure of the firmware or of the start, not only for the failure
// event: it is the only restart that has been observed
void
IrisSc8280xp::restart(void)
{
	say("decoder: RECOVERY: restart (spec 6.7.1) step 1: secure call 0x42000206(9)%s", fFwInit || fFwLoaded ? "" : ": no image was set up, skipped");
	if (fFwInit || fFwLoaded)
		firmwareShutdown();
	fFwLoaded = fFwActive = fFwBooted = false;
	fCore->stopInterrupt();
	fFwRunning = false;
	say("decoder: RECOVERY: restart step 2: the register half of the power-down of section 8");
	powerDown();
	fCore->smmuFaultAt("after the restart's power-down");
	say("decoder: RECOVERY: restart step 3: queue memory 0x%08x and side page 0x%08x unmapped, freed. fresh pages at the same addresses at the next start",
	    fQueue.iova, fSide.iova);
	bool unmapped = true;
	if (fQueueMapped) {
		unmapped = fCore->smmuUnmap(fQueue.iova, fQueue.alloc) && fCore->smmuUnmap(fSide.iova, fSide.alloc);
		fQueueMapped = false;
	}
	if (unmapped) {
		fCore->freeBuf(&fQueue);
		fCore->freeBuf(&fSide);
	} else {
		// the codec may still reach them through a stale TLB entry: kept out of use for good
		say("decoder: the SMMU did not confirm the unmap of the queue memory: its pages are kept out of use");
		bzero(&fQueue, sizeof(fQueue));
		bzero(&fSide, sizeof(fSide));
	}
	fQueuesFresh = true;
	fFwSuspect = true;
	say("decoder: RECOVERY: restart steps 4 and 5 (power-up, the load of section 3, the writes of 4.4 and system init) follow when the next session opens");
}

// spec 6.7: what the report needs to show when the decoder fails. Called before power goes, the core
// adds the SMMU's fault registers
void
IrisSc8280xp::reportFailure(void)
{
	const char *name = "decoder";
	char text[200];

	say("  %s: last packet received: type 0x%08x, %u bytes: %x %x %x %x %x %x %x %x %x %x", name, fCur->last[1], fCur->lastBytes,
	    fCur->last[2], fCur->last[3], fCur->last[4], fCur->last[5], fCur->last[6], fCur->last[7], fCur->last[8], fCur->last[9], fCur->last[10], fCur->last[11]);
	say("  %s: last packet sent: type 0x%08x, %u bytes: %x %x", name, fCur->lastSent[1], fCur->lastSent[0], fCur->lastSent[2], fCur->lastSent[3]);
	if (fCur->fatal)
		say("  %s: failure event: 0x00021001, %u bytes: %x %x %x %x %x", name, fCur->fatalBytes, fCur->fatalWords[2], fCur->fatalWords[3],
		    fCur->fatalWords[4], fCur->fatalWords[5], fCur->fatalWords[6]);
	else
		say("  %s: failure event: none received", name);
	sidePageText(text, sizeof(text));
	say("  %s: side page text: \"%s\"", name, text);
	if (fCodecOn)
		say("  %s: 0x0aaa004c reads 0x%08x, 0x0aab000c reads 0x%08x, %u interrupts taken%s", name, irisRd(fCodec, 0xa004c),
		    irisRd(fCodec, 0xb000c), fIrqCount, fIrqOdd != 0 ? ", one with 0x0aab000c not 0x4" : "");
	logQueues();
}

// the session whose packets the code now running sends and waits on, the system packets' otherwise
void
IrisSc8280xp::setCurrent(IrisStream *s)
{
	fCur = s != NULL && sc(s) != NULL ? &sc(s)->m : &fS;
}

// a failure event, a packet the spec does not describe or a nonzero status ends a wait at once
bool
IrisSc8280xp::aborted(void)
{
	return fCur->fatal || fCur->unknownEvent || fCur->status != 0;
}

void
IrisSc8280xp::explainWait(const char *what, uint32_t ms)
{
	if (fCur->fatal)
		say("%s: the firmware sent its failure event instead", what);
	else if (fCur->unknownEvent)
		say("%s: stopped by a packet the spec does not describe", what);
	else if (fCur->status != 0)
		say("%s: stopped by status 0x%x", what, fCur->status);
	else
		say("%s: nothing after %u ms", what, ms);
}
