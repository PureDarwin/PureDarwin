// PDQcomIrisCore.cpp - the decoder's core: sessions for clients, access units in, NV12 frames out
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/clock.h>
#include <kern/thread_call.h>

#include "PDQcomIris.h"
#include "PDQcomIrisUser.h"

enum {
	kCallWaitMs = 100,              // the longest a frame or drain call waits: other sessions share the lock
	// the idle period before the hardware is suspended: about what the sc8280xp's test equipment
	// waited (spec 8), and short enough that a session that ends with its client is followed by a
	// suspend soon after
	kIdleMs = 1500,
};

bool
irisPoll(volatile uint8_t *base, uint32_t off, uint32_t mask, uint32_t want, uint32_t us, uint32_t *last)
{
	uint32_t v = 0;

	for (uint32_t t = 0;; t += 10) {
		v = irisRd(base, off);
		if ((v & mask) == want || t >= us)
			break;
		IODelay(10);
	}
	if (last != NULL)
		*last = v;
	return (v & mask) == want;
}

// ---- the interrupt and the waits

// the backend acknowledges. the queue is drained by the waiting thread
void
PDQcomIris::interruptOccurred(IOInterruptEventSource *src, int count)
{
	(void)src;
	(void)count;
	IOLockLock(fLock);
	if (fIrqLive)
		fChip->interrupt();
	IOLockWakeup(fLock, &fEvent, false);
	IOLockUnlock(fLock);
}

// without an interrupt the decoder still runs: every wait also takes messages in each few milliseconds
bool
PDQcomIris::startInterrupt(void)
{
	if (fInterrupt == NULL) {
		fWorkLoop = IOWorkLoop::workLoop();
		fInterrupt = IOInterruptEventSource::interruptEventSource(this,
		    OSMemberFunctionCast(IOInterruptEventAction, this, &PDQcomIris::interruptOccurred), fProvider, 0);
		if (fWorkLoop == NULL || fInterrupt == NULL || fWorkLoop->addEventSource(fInterrupt) != kIOReturnSuccess) {
			say("no interrupt from the device tree node: queue 1 is polled");
			OSSafeReleaseNULL(fInterrupt);
			OSSafeReleaseNULL(fWorkLoop);
			return false;
		}
	}
	IOLockLock(fLock);
	fIrqLive = true;
	IOLockUnlock(fLock);
	fInterrupt->enable();
	return true;
}

void
PDQcomIris::stopInterrupt(void)
{
	IOLockLock(fLock);
	fIrqLive = false;
	IOLockUnlock(fLock);
	if (fInterrupt != NULL)
		fInterrupt->disable();
}

void
PDQcomIris::lockQueues(void)
{
	IOLockLock(fLock);
}

void
PDQcomIris::unlockQueues(void)
{
	IOLockUnlock(fLock);
}

// waits for one of three things, taking messages in on every interrupt and every 5 ms. A failure the
// backend reports for the session it acts for ends the wait at once
bool
PDQcomIris::waitOn(int kind, const void *p, uint32_t arg, uint32_t ms, const char *what)
{
	uint64_t deadline, now, slice;
	bool ok = false;

	clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
	IOLockLock(fLock);
	for (;;) {
		fChip->poll();
		if (fChip->aborted())
			break;
		if (kind == kWaitFlag)
			ok = *(const bool *)p;
		else if (kind == kWaitAtLeast)
			ok = *(const uint32_t *)p >= arg;
		else
			ok = *(const uint32_t *)p != arg;
		if (ok)
			break;
		clock_get_uptime(&now);
		if (now >= deadline)
			break;
		clock_interval_to_deadline(5, kMillisecondScale, &slice);
		IOLockSleepDeadline(fLock, &fEvent, slice, THREAD_UNINT);
	}
	IOLockUnlock(fLock);
	if (ok)
		return true;
	if (what == NULL)
		return false;                   // the caller words its own failure
	fChip->explainWait(what, ms);
	return false;
}

bool
PDQcomIris::waitFor(const bool *flag, uint32_t ms, const char *what)
{
	return waitOn(kWaitFlag, flag, 0, ms, what);
}

bool
PDQcomIris::waitCount(const uint32_t *counter, uint32_t want, uint32_t ms, const char *what)
{
	return waitOn(kWaitAtLeast, counter, want, ms, what);
}

// ---- addresses and memory, per session

// the codec's addresses for session buffers: 64 KB units of the backend's window, handed out from
// the top down. 0 if nothing fits
uint32_t
PDQcomIris::iovaAlloc(uint32_t bytes)
{
	uint32_t units = (bytes + 0xffff) >> 16, run = 0;

	if (units == 0 || units > fIovaUnits)
		return 0;
	for (uint32_t u = fIovaUnits; u-- > 0;) {
		run = (fIovaMap[u / 8] & (1u << (u % 8))) != 0 ? 0 : run + 1;
		if (run == units) {
			for (uint32_t k = u; k < u + units; k++)
				fIovaMap[k / 8] |= 1u << (k % 8);
			return fIovaFloor + (u << 16);
		}
	}
	return 0;
}

void
PDQcomIris::iovaFree(uint32_t iova, uint32_t bytes)
{
	uint32_t first = (iova - fIovaFloor) >> 16, units = (bytes + 0xffff) >> 16;

	for (uint32_t k = first; k < first + units && k < fIovaUnits; k++)
		fIovaMap[k / 8] &= ~(1u << (k % 8));
}

// a buffer of a session, mapped for the codec. With cpu it is contiguous and has the uncached view
// the driver reads and writes through. without, it is whatever pages there are, zeroed, since only
// the codec ever looks at it
IrisBuf *
PDQcomIris::streamNewBuf(IrisStream *s, uint32_t size, bool cpu)
{
	uint32_t alloc = (size + 0xfff) & ~0xfffu;
	uint32_t at = s->numBufs;
	uint32_t iova;

	// a slot freed by dropBuf first
	for (uint32_t i = 0; i < s->numBufs && at == s->numBufs; i++)
		if (s->bufs[i].bmd == NULL && s->bufs[i].alloc == 0)
			at = i;
	IrisBuf *b = &s->bufs[at];
	if (at >= kIrisStreamBufs || size == 0) {
		say("decoder: no slot for a buffer of 0x%x bytes", size);
		return NULL;
	}
	if ((iova = iovaAlloc(alloc)) == 0) {
		say("decoder: no address range left for a buffer of 0x%x bytes", size);
		return NULL;
	}
	if (cpu) {
		if (!allocBuf(b, size, iova)) {
			say("decoder: no memory for a buffer of 0x%x bytes", size);
			iovaFree(iova, alloc);
			return NULL;
		}
		if (!smmuMap(b->iova, b->phys, b->alloc)) {
			// smmuMap may have mapped part of the range before it failed
			say("decoder: could not map a buffer of 0x%x bytes", size);
			releaseBuf(b, iova, alloc);
			return NULL;
		}
	} else {
		vm_size_t whole = round_page(alloc);
		bool ok = true;

		bzero(b, sizeof(*b));
		b->bmd = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, kIODirectionInOut, whole,
		    0x0000000fffffc000ULL);
		if (b->bmd == NULL || b->bmd->prepare() != kIOReturnSuccess) {
			say("decoder: no memory for a buffer of 0x%x bytes", size);
			OSSafeReleaseNULL(b->bmd);
			iovaFree(iova, alloc);
			return NULL;
		}
		bzero(b->bmd->getBytesNoCopy(), whole);
		b->bmd->performOperation(kIOMemoryIncoherentIOFlush, 0, whole);
		b->iova = iova;
		b->size = size;
		b->alloc = alloc;
		for (uint32_t off = 0; ok && off < alloc;) {
			IOByteCount seg = 0;
			uint64_t phys = b->bmd->getPhysicalSegment(off, &seg, kIOMemoryMapperNone);
			uint32_t n = seg > alloc - off ? alloc - off : (uint32_t)seg;

			n &= ~0xfffu;
			ok = phys != 0 && n != 0 && smmuMap(iova + off, phys, n);
			off += n;
		}
		if (!ok) {
			say("decoder: could not map a buffer of 0x%x bytes", size);
			releaseBuf(b, iova, alloc);
			return NULL;
		}
	}
	if (at == s->numBufs)
		s->numBufs++;
	return b;
}

// a buffer's codec addresses unmapped, then its memory and addresses freed. If the TLB invalidate
// did not complete the codec may still reach the pages through a stale entry: then neither the
// pages nor the addresses are reused, they are left allocated for good
void
PDQcomIris::releaseBuf(IrisBuf *b, uint32_t iova, uint32_t alloc)
{
	if (alloc != 0 && !smmuUnmap(iova, alloc)) {
		say("decoder: the SMMU did not confirm the unmap of 0x%08x+0x%x: its pages are kept out of use", iova, alloc);
		bzero(b, sizeof(*b));
		return;
	}
	if (alloc != 0)
		iovaFree(iova, alloc);
	freeBuf(b);
}

// one buffer of a session unmapped and freed, its slot left for streamNewBuf
void
PDQcomIris::dropBuf(IrisBuf *b)
{
	if (b == NULL || b->alloc == 0)
		return;
	releaseBuf(b, b->iova, b->alloc);
}

// every buffer of the session unmapped and freed, and the frames that were in them gone
void
PDQcomIris::streamFreeBufs(IrisStream *s)
{
	for (uint32_t i = 0; i < s->numBufs; i++)
		releaseBuf(&s->bufs[i], s->bufs[i].iova, s->bufs[i].alloc);
	s->numBufs = 0;
	s->readyHead = s->readyCount = 0;
	fChip->streamBuffersGone(s);
}

// spec 14.19: after a session died with its buffers queued, the codec made an access into one of
// them at the next power-up, which faulted because they were unmapped by then, and the firmware did
// not start. The test equipment still had them mapped at its restart (spec 6.7.1). So a session
// that dies with the firmware leaves its buffers mapped, with their memory and addresses, and they
// go once a start has come up
struct IrisHeld {
	IrisBuf b;
	IrisHeld *next;
};

void
PDQcomIris::streamHoldBufs(IrisStream *s)
{
	for (uint32_t i = 0; i < s->numBufs; i++) {
		IrisBuf *b = &s->bufs[i];
		IrisHeld *h;

		if (b->alloc == 0)
			continue;
		if ((h = IONewZero(IrisHeld, 1)) == NULL) {
			releaseBuf(b, b->iova, b->alloc);
			continue;
		}
		h->b = *b;
		h->next = fHeld;
		fHeld = h;
		fHeldCount++;
		fHeldBytes += b->alloc;
		bzero(b, sizeof(*b));
	}
	s->numBufs = 0;
	s->readyHead = s->readyCount = 0;
	fChip->streamBuffersGone(s);
}

void
PDQcomIris::heldRelease(const char *when)
{
	if (fHeld == NULL)
		return;
	say("decoder: RECOVERY: %u buffers (%llu KB) of the sessions that died with the firmware kept mapped until %s, released now",
	    fHeldCount, fHeldBytes >> 10, when);
	while (fHeld != NULL) {
		IrisHeld *h = fHeld;

		fHeld = h->next;
		releaseBuf(&h->b, h->b.iova, h->b.alloc);
		IODelete(h, IrisHeld, 1);
	}
	fHeldCount = 0;
	fHeldBytes = 0;
}

bool
PDQcomIris::frameReady(IrisStream *s, const IrisFrame *f)
{
	if (s->readyCount >= kIrisReady)
		return false;
	s->ready[(s->readyHead + s->readyCount++) % kIrisReady] = *f;
	return true;
}

void
PDQcomIris::rememberPts(IrisStream *s, uint32_t tag, int64_t pts)
{
	s->ts[s->tsNext % kIrisStamps].tag = tag;
	s->ts[s->tsNext % kIrisStamps].pts = pts;
	s->tsNext++;
}

// ---- failure

// Something went wrong that cannot be confined to one session: everything known goes to the log and
// the report, the backend restarts the hardware, every session is failed and its memory freed.
// Always false
bool
PDQcomIris::streamFail(IrisStream *s, const char *why)
{
	if (s != NULL)
		say("decoder: session 0x%08x: %s", fChip->streamId(s), why);
	else
		say("decoder: %s", why);
	fChip->setCurrent(s);
	reportFailure();
	fChip->restart();
	for (IrisStream *e = fDecs; e != NULL; e = e->next) {
		if (!e->failed && e != s)
			say("decoder: session 0x%08x ends with it", fChip->streamId(e));
		e->failed = true;
		e->open = false;
		streamHoldBufs(e);
	}
	fChip->setCurrent(NULL);
	return false;
}

// A stream the backend will not decode, on hardware that is answering: the hardware session ends as
// an ordinary one does, so the hardware and every other session go on. Only if that fails, or the
// hardware has stopped answering properly by now, does it become a failure of everything: the
// buffers of an open session are never freed while the firmware may still hold them. The session is
// failed either way: its calls return an error from now on. Always false
bool
PDQcomIris::streamRefuse(IrisStream *s, const char *why)
{
	say("decoder: session 0x%08x refused: %s", fChip->streamId(s), why);
	if (s->open && !s->failed && !fChip->streamHealthy(s))
		return streamFail(s, why);
	if (s->open && !s->failed) {
		s->ended = true;
		if (!fChip->streamFinish(s))
			return false;           // the backend has called streamFail
	}
	s->failed = true;
	s->open = false;
	streamFreeBufs(s);
	return false;
}

// ---- the hardware under the sessions

// the hardware running and answering, from whatever state it is in: the SMMU route first, then the
// backend. A firmware that does not come up is reported and restarted (startFailed, which the backend
// calls at that point. a start that fails before it got that far is not)
bool
PDQcomIris::streamEnsureRunning(void)
{
	bool fresh = false;

	if (fRouted && fChip->running())
		return true;
	if (!fChip->prepare() || !mapSmmu())
		return false;
	if (!fRouted) {
		if (!smmuAttach()) {
			say("decoder: no SMMU route for the codec");
			return false;
		}
		fRouted = true;
		fresh = true;
		bzero(fIovaMap, (fIovaUnits + 7) / 8);
	}
	fChip->setCurrent(NULL);
	if (!fChip->start(fresh))
		return false;
	heldRelease("the firmware came up again");
	return true;
}

void
PDQcomIris::startFailed(void)
{
	reportFailure();
	fChip->restart();
}

// ---- one session

// one access unit into the hardware. An access unit after a drain starts a new hardware session.
// frames not fetched are gone
IOReturn
PDQcomIris::streamDecode(IrisStream *s, IOMemoryDescriptor *desc, const void *data, uint32_t len, int64_t pts)
{
	if (s->failed)
		return kIOReturnIOError;
	if (len == 0 || len > fChip->inputLimit(s->codec))
		return kIOReturnBadArgument;
	if (s->ended && !fChip->streamFinish(s))
		return kIOReturnIOError;
	if (!s->open) {
		s->ended = false;
		s->tsNext = 0;
		s->framesOut = s->ausIn = 0;
		if (!fChip->streamBegin(s))
			return kIOReturnIOError;
	}
	return fChip->streamInput(s, desc, data, len, pts);
}

// the oldest decoded frame, copied out without the padding of the hardware's buffer: width x height
// luma bytes, then the interleaved CbCr rows. The buffer goes back to the backend
IOReturn
PDQcomIris::streamFrame(IrisStream *s, uint32_t waitMs, IOMemoryDescriptor *desc, void *out, uint32_t capacity, uint64_t *result)
{
	result[0] = kPDIrisFrameNone;
	result[1] = result[2] = result[3] = result[4] = 0;
	result[5] = s->framesOut;
	if (s->failed)
		return kIOReturnIOError;
	if (!s->open) {
		result[0] = kPDIrisFrameEnd;
		return kIOReturnSuccess;
	}
	if (!fChip->streamPump(s, true))
		return kIOReturnIOError;
	if (s->readyCount == 0 && waitMs != 0 && !s->ended) {
		waitOn(kWaitNotEqual, &s->readyCount, 0, waitMs > kCallWaitMs ? kCallWaitMs : waitMs, NULL);
		if (!fChip->streamPump(s, false))
			return kIOReturnIOError;
	}
	if (s->readyCount == 0) {
		if (s->ended) {
			if (!fChip->streamFinish(s))
				return kIOReturnIOError;
			result[0] = kPDIrisFrameEnd;
		}
		return kIOReturnSuccess;
	}

	IrisFrame f = s->ready[s->readyHead];
	IrisBuf *b = f.b;
	// the sizes come from the firmware: every check is done in 64 bits so that nothing wraps
	uint64_t w = f.width, h = f.height, stride = f.stride;
	uint64_t cw = (w + 1) & ~1ull, ch = (h + 1) / 2;
	uint64_t bytes = w * h + cw * ch;
	uint64_t end = (uint64_t)f.uvOffset + ch * stride;       // the end of the last CbCr row

	if (b == NULL || w == 0 || h == 0 || cw > stride || (uint64_t)f.yOffset + h * stride > f.uvOffset ||
	    f.filled > b->alloc || end > b->alloc || bytes > 0xffffffffull) {
		say("decoder: output of %llux%llu, %u bytes, in a buffer of 0x%x bytes laid out for stride %llu", w, h, f.filled,
		    b != NULL ? b->alloc : 0, stride);
		streamFail(s, "an output frame does not fit the session");
		return kIOReturnIOError;
	}
	if (bytes > capacity)
		return kIOReturnNoSpace;        // the frame stays where it is

	const uint8_t *src = (const uint8_t *)b->va;
	if ((s->flags & kPDIrisOpenCachedRead) != 0) {
		// the cpu's cached view, after dropping whatever the cache holds of the buffer: the codec's
		// writes do not pass through this cpu's cache
		src = (const uint8_t *)b->bmd->getBytesNoCopy();
		for (uintptr_t p = (uintptr_t)src & ~63ul; p < (uintptr_t)src + end; p += 64)
			__asm__ volatile ("dc ivac, %0" : : "r"(p) : "memory");
		__asm__ volatile ("dsb sy" ::: "memory");
	}
	uint32_t at = 0;
	for (uint32_t plane = 0; plane < 2; plane++) {
		uint64_t base = plane == 0 ? f.yOffset : f.uvOffset, rows = plane == 0 ? h : ch;
		uint32_t n = (uint32_t)(plane == 0 ? w : cw);

		for (uint64_t y = 0; y < rows; y++, at += n) {
			if (desc != NULL) {
				if (desc->writeBytes(at, src + base + y * stride, n) != n)
					return kIOReturnVMError;
			} else {
				memcpy((uint8_t *)out + at, src + base + y * stride, n);
			}
		}
	}

	int64_t pts = (int64_t)f.tag;
	for (uint32_t i = 0; i < kIrisStamps && i < s->tsNext; i++) {
		uint32_t k = (s->tsNext - 1 - i) % kIrisStamps;

		if (s->ts[k].tag == f.tag) {
			pts = s->ts[k].pts;
			break;
		}
	}
	s->readyHead = (s->readyHead + 1) % kIrisReady;
	s->readyCount--;
	s->framesOut++;
	if (!fChip->frameDone(s, &f, false))
		return kIOReturnIOError;
	result[0] = kPDIrisFrameReady;
	result[1] = (uint64_t)pts;
	result[2] = w;
	result[3] = h;
	result[4] = bytes;
	result[5] = s->framesOut;
	return kIOReturnSuccess;
}

// the end of stream: success once every access unit sent is decoded and its frame ready.
// kIOReturnTimeout while not, after at most waitMs: the caller fetches frames and calls again
IOReturn
PDQcomIris::streamDrain(IrisStream *s, uint32_t waitMs)
{
	if (s->failed)
		return kIOReturnIOError;
	if (!s->open || s->ended)
		return kIOReturnSuccess;
	return fChip->streamDrain(s, waitMs);
}

// ---- sessions for clients

IOReturn
PDQcomIris::streamOpen(void *owner, uint32_t codec, uint32_t width, uint32_t height, uint32_t flags, uint64_t *handle)
{
	IOReturn ret = kIOReturnSuccess;

	if (codec >= 32 || (fChip->codecs() & (1u << codec)) == 0)
		return kIOReturnUnsupported;
	if ((width != 0 || height != 0) && !fChip->openAllowed(codec, width, height, flags))
		return kIOReturnUnsupported;
	IOLockLock(fHwLock);
	if (fStopping) {
		IOLockUnlock(fHwLock);
		return kIOReturnNotReady;
	}
	// every caller is root, so the limit is one for all of them: what runs out is memory and the
	// firmware's sessions, which the clients share. A failed session counts until it is closed
	uint32_t count = 0;
	for (IrisStream *e = fDecs; e != NULL; e = e->next)
		count++;
	if (count >= kIrisMaxSessions) {
		IOLockUnlock(fHwLock);
		return kIOReturnNoResources;
	}
	thread_call_cancel(fIdleCall);
	if (fDecs == NULL) {
		// the report is the log of the sessions open together
		IOLockLock(fReportLock);
		fReportLen = 0;
		fReport[0] = 0;
		IOLockUnlock(fReportLock);
	}
	IrisStream *s = IONewZero(IrisStream, 1);
	if (s == NULL) {
		ret = kIOReturnNoMemory;
	} else if (!streamEnsureRunning()) {
		IODelete(s, IrisStream, 1);
		ret = kIOReturnNotReady;
	} else {
		s->owner = owner;
		s->handle = ++fHandles;
		s->codec = codec;
		s->flags = flags;
		s->annW = width;
		s->annH = height;
		if (!fChip->streamCreate(s)) {
			IODelete(s, IrisStream, 1);
			ret = kIOReturnNoMemory;
		} else {
			s->next = fDecs;
			fDecs = s;
			*handle = s->handle;
		}
	}
	if (fDecs == NULL && fChip->running())
		streamArmIdle();
	IOLockUnlock(fHwLock);
	return ret;
}

void
PDQcomIris::streamArmIdle(void)
{
	uint64_t deadline;

	if (fStopping)
		return;                 // stop() takes the hardware down itself
	clock_interval_to_deadline(kIdleMs, kMillisecondScale, &deadline);
	thread_call_enter_delayed(fIdleCall, deadline);
}

// one session ended properly and removed. Called with fHwLock held
void
PDQcomIris::streamCloseOne(IrisStream *s)
{
	fChip->setCurrent(s);
	if (s->open && !s->failed) {
		// the end of stream is sent and waited for, and the frames nobody will fetch are let go
		for (int tries = 0; tries < 60 && !s->failed && !s->ended; tries++) {
			if (fChip->streamDrain(s, kCallWaitMs) != kIOReturnTimeout)
				break;
			while (s->readyCount > 0 && !s->failed) {
				IrisFrame f = s->ready[s->readyHead];

				s->readyHead = (s->readyHead + 1) % kIrisReady;
				s->readyCount--;
				fChip->frameDone(s, &f, true);
			}
		}
		if (!s->failed && s->ended)
			fChip->streamFinish(s);
		else if (!s->failed)
			streamFail(s, "the session could not be drained at close");
	}
	streamFreeBufs(s);
	for (IrisStream **link = &fDecs; *link != NULL; link = &(*link)->next)
		if (*link == s) {
			*link = s->next;
			break;
		}
	fChip->streamDestroy(s);
	IODelete(s, IrisStream, 1);
	fChip->setCurrent(NULL);
	// the hardware stays up while a session is open and is suspended when none is
	if (fDecs == NULL && fChip->running())
		streamArmIdle();
}

// handle 0: every session of the owner, which is what a client that goes away leaves behind
void
PDQcomIris::streamClose(void *owner, uint32_t handle)
{
	IOLockLock(fHwLock);
	for (IrisStream *s = fDecs, *next; s != NULL; s = next) {
		next = s->next;
		if (s->owner == owner && (handle == 0 || s->handle == handle))
			streamCloseOne(s);
	}
	IOLockUnlock(fHwLock);
}

// for stop(), with fHwLock held and fStopping set: every session closed, then the restart of spec
// 6.7.1 as it was observed (the shutdown call on the running firmware, power-down, the queue memory
// unmapped and freed). The next start loads the firmware as it does after a failure. Last the SMMU
// route goes, so nothing the codec could still reach is freed before
void
PDQcomIris::streamShutdown(void)
{
	while (fDecs != NULL)
		streamCloseOne(fDecs);
	if (!fRouted)
		return;                 // the hardware was never started
	fChip->restart();
	heldRelease("the driver stopped");
	stopInterrupt();
	smmuDetach();
	fRouted = false;
}

void
PDQcomIris::streamIdle(thread_call_param_t self, thread_call_param_t)
{
	PDQcomIris *me = (PDQcomIris *)self;

	IOLockLock(me->fHwLock);
	if (me->fDecs == NULL && me->fRouted && me->fChip->running()) {
		me->fChip->setCurrent(NULL);
		me->say("decoder: no session for 1.5 s, suspending (spec 8)");
		me->fChip->suspend();
		me->smmuFaultAt("after the idle suspend");
	}
	IOLockUnlock(me->fHwLock);
}

void
PDQcomIris::streamInfo(uint64_t *result)
{
	uint32_t open = 0, lng = 0, shrt = 0;

	IOLockLock(fHwLock);
	for (IrisStream *s = fDecs; s != NULL; s = s->next)
		open++;
	result[3] = fChip->running() ? 1 : 0;
	IOLockUnlock(fHwLock);
	fChip->maxSize(&lng, &shrt);
	result[0] = fChip->codecs();
	result[1] = lng;
	result[2] = shrt;
	result[4] = fChip->codecsPassed();
	result[5] = open;
}

// every call runs under fHwLock: one thing at a time touches the hardware, and no call waits long,
// so that the sessions take turns
IOReturn
PDQcomIris::streamCall(void *owner, uint32_t selector, IOExternalMethodArguments *args)
{
	const uint64_t *in = args->scalarInput;
	uint64_t *out = args->scalarOutput;
	IOReturn ret = kIOReturnBadArgument;
	IrisStream *s;

	switch (selector) {
	case kPDIrisOpen:
		if (args->scalarInputCount != 4 || args->scalarOutputCount < 1)
			return kIOReturnBadArgument;
		args->scalarOutputCount = 1;
		return streamOpen(owner, (uint32_t)in[0], (uint32_t)in[1], (uint32_t)in[2], (uint32_t)in[3], out);
	case kPDIrisClose:
		if (args->scalarInputCount != 1 || in[0] == 0)
			return kIOReturnBadArgument;
		streamClose(owner, (uint32_t)in[0]);
		return kIOReturnSuccess;
	case kPDIrisInfo:
		if (args->scalarOutputCount < 6)
			return kIOReturnBadArgument;
		streamInfo(out);
		args->scalarOutputCount = 6;
		return kIOReturnSuccess;
	default:
		break;
	}
	if (args->scalarInputCount < 1)
		return kIOReturnBadArgument;

	IOLockLock(fHwLock);
	for (s = fDecs; s != NULL && (s->owner != owner || s->handle != (uint32_t)in[0]); s = s->next)
		;
	if (s == NULL) {
		IOLockUnlock(fHwLock);
		return kIOReturnNotOpen;
	}
	fChip->setCurrent(s);
	switch (selector) {
	case kPDIrisDecode:
		if (args->scalarInputCount != 3)
			break;
		if (args->structureInputDescriptor != NULL) {
			IOMemoryDescriptor *md = args->structureInputDescriptor;
			IOByteCount len = md->getLength();

			if (len == 0 || len > fChip->inputLimit(s->codec))
				break;
			if (md->prepare(kIODirectionOut) != kIOReturnSuccess) {
				ret = kIOReturnVMError;
				break;
			}
			ret = streamDecode(s, md, NULL, (uint32_t)len, (int64_t)in[1]);
			md->complete(kIODirectionOut);
		} else if (args->structureInput != NULL && args->structureInputSize != 0) {
			ret = streamDecode(s, NULL, args->structureInput, args->structureInputSize, (int64_t)in[1]);
		}
		break;
	case kPDIrisFrame:
		if (args->scalarInputCount != 2 || args->scalarOutputCount < 6)
			break;
		if (args->structureOutputDescriptor != NULL) {
			IOMemoryDescriptor *md = args->structureOutputDescriptor;

			if (md->prepare(kIODirectionIn) != kIOReturnSuccess) {
				ret = kIOReturnVMError;
				break;
			}
			ret = streamFrame(s, (uint32_t)in[1], md, NULL, (uint32_t)md->getLength(), out);
			md->complete(kIODirectionIn);
			args->structureOutputDescriptorSize = ret == kIOReturnSuccess ? (uint32_t)out[4] : 0;
		} else {
			ret = streamFrame(s, (uint32_t)in[1], NULL, args->structureOutput, args->structureOutputSize, out);
			args->structureOutputSize = ret == kIOReturnSuccess ? (uint32_t)out[4] : 0;
		}
		args->scalarOutputCount = 6;
		break;
	case kPDIrisDrain:
		if (args->scalarInputCount != 1)
			break;
		ret = streamDrain(s, kCallWaitMs);
		break;
	default:
		ret = kIOReturnUnsupported;
		break;
	}
	fChip->setCurrent(NULL);
	IOLockUnlock(fHwLock);
	return ret;
}

// ---- the user client: any number of sessions per connection

class PDQcomIrisUserClient : public IOUserClient
{
	OSDeclareDefaultStructors(PDQcomIrisUserClient);

public:
	bool initWithTask(task_t owningTask, void *securityID, UInt32 type) APPLE_KEXT_OVERRIDE;
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch,
	    OSObject *target, void *reference) APPLE_KEXT_OVERRIDE;

	void free(void) APPLE_KEXT_OVERRIDE;

private:
	void closeSessions(void);

	PDQcomIris *fOwner;
	// held across every call and across the close, so that a session cannot be opened for a
	// connection whose sessions have already been closed
	IOLock *fCallLock;
	bool fClosed;
};

OSDefineMetaClassAndStructors(PDQcomIrisUserClient, IOUserClient);

bool
PDQcomIrisUserClient::initWithTask(task_t owningTask, void *securityID, UInt32 type)
{
	// the decoder powers hardware and loads firmware: root only
	if (clientHasPrivilege(owningTask, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
		return false;
	if (!IOUserClient::initWithTask(owningTask, securityID, type))
		return false;
	fCallLock = IOLockAlloc();
	return fCallLock != NULL;
}

void
PDQcomIrisUserClient::free(void)
{
	if (fCallLock != NULL)
		IOLockFree(fCallLock);
	fCallLock = NULL;
	IOUserClient::free();
}

// whatever the connection has open is closed properly, once
void
PDQcomIrisUserClient::closeSessions(void)
{
	IOLockLock(fCallLock);
	if (!fClosed && fOwner != NULL)
		fOwner->streamClose(this, 0);
	fClosed = true;
	IOLockUnlock(fCallLock);
}

bool
PDQcomIrisUserClient::start(IOService *provider)
{
	fOwner = OSDynamicCast(PDQcomIris, provider);
	return fOwner != NULL && IOUserClient::start(provider);
}

// also what happens when the client dies: whatever it had open is closed properly
IOReturn
PDQcomIrisUserClient::clientClose(void)
{
	closeSessions();
	if (!isInactive())
		terminate();
	return kIOReturnSuccess;
}

void
PDQcomIrisUserClient::stop(IOService *provider)
{
	closeSessions();
	IOUserClient::stop(provider);
}

IOReturn
PDQcomIrisUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *,
    OSObject *, void *)
{
	IOReturn ret = kIOReturnNotAttached;

	IOLockLock(fCallLock);
	if (fOwner != NULL && !fClosed && !isInactive())
		ret = fOwner->streamCall(this, selector, args);
	IOLockUnlock(fCallLock);
	return ret;
}
