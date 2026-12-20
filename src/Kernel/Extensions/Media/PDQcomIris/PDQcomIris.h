// PDQcomIris.h - Qualcomm video decoder: the chip-independent core
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDQCOMIRIS_H
#define PDQCOMIRIS_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/thread_call.h>

#include "PDQcomIrisBackend.h"

struct sysctl_req;
struct IrisHeld;
struct IOExternalMethodArguments;

enum {
	kIrisReportBytes = 262144,
	kIrisDeferBytes = 8192,
};

class PDQcomIris : public IOService
{
	OSDeclareDefaultStructors(PDQcomIris);

public:
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	void free(void) APPLE_KEXT_OVERRIDE;

	// machdep.pdiris_report
	int copyReport(struct sysctl_req *req);

	// the decoder, for its user client (PDQcomIrisCore.cpp). streamClose with handle 0 closes every
	// session of the owner
	IOReturn streamCall(void *owner, uint32_t selector, IOExternalMethodArguments *args);
	void streamClose(void *owner, uint32_t handle);

	// ---- for the backend
	// the report and the kernel log. deferSay(true) holds lines back until deferSay(false), for
	// sequences where a log line between two register writes costs time the hardware does not have
	void say(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
	void sayLine(const char *line, bool console = true);
	void deferSay(bool on);
	// contiguous memory below 64 GB with an uncached view, mapped nowhere yet (iova is only recorded)
	bool allocBuf(IrisBuf *b, uint32_t size, uint32_t iova);
	void freeBuf(IrisBuf *b);
	// a buffer of a session at the next free address of the backend's window, mapped for the codec.
	// with cpu contiguous and with the uncached view. dropBuf unmaps and frees one of them
	IrisBuf *streamNewBuf(IrisStream *s, uint32_t size, bool cpu);
	void dropBuf(IrisBuf *b);
	void streamFreeBufs(IrisStream *s);
	// the buffers of a session that died with the firmware: kept mapped until the next start has come
	// up, then released (spec 14.19)
	void streamHoldBufs(IrisStream *s);
	void heldRelease(const char *when);
	// the codec's SMMU route
	bool smmuMap(uint32_t iova, uint64_t phys, uint32_t size);
	// false: the TLB invalidate did not complete, so the codec may still reach the range
	bool smmuUnmap(uint32_t iova, uint32_t size);
	void smmuFaultAt(const char *where);
	uint32_t smmuFsr(void);
	// the interrupt: on while the firmware runs
	bool startInterrupt(void);
	void stopInterrupt(void);
	// the queue lock: messages and the waits on them
	void lockQueues(void);
	void unlockQueues(void);
	// waits, taking messages in on every interrupt and every 5 ms, stopped early when the backend
	// reports a failure. if 'what' is NULL there is no log line on failure
	bool waitOn(int kind, const void *p, uint32_t arg, uint32_t ms, const char *what);
	bool waitFor(const bool *flag, uint32_t ms, const char *what);
	bool waitCount(const uint32_t *counter, uint32_t want, uint32_t ms, const char *what);
	// the sessions, for a backend that routes messages to them
	IrisStream *streams(void) { return fDecs; }
	// a decoded picture onto the session's ready queue (false: the queue is full), and the client
	// timestamp an input's tag stands for
	bool frameReady(IrisStream *s, const IrisFrame *f);
	void rememberPts(IrisStream *s, uint32_t tag, int64_t pts);
	// what to do when something fails: every session ended, the hardware restarted (streamFail). or
	// one stream not decoded, the rest going on (streamRefuse). Both return false
	bool streamFail(IrisStream *s, const char *why);
	bool streamRefuse(IrisStream *s, const char *why);
	// the firmware did not come up at a start: reported, and the backend's restart done
	void startFailed(void);
	IOService *provider(void) { return fProvider; }

private:
	// PDQcomIris.cpp
	bool mapSmmu(void);
	void unmapResources(void);
	void reportFailure(void);

	// PDQcomIrisSmmu.cpp
	bool smmuAttach(void);
	void smmuDetach(void);
	void smmuDetachPart(uint32_t part);
	bool smmuFlush(void);
	void smmuLogFault(void);

	// PDQcomIrisCore.cpp
	void interruptOccurred(IOInterruptEventSource *src, int count);
	uint32_t iovaAlloc(uint32_t bytes);
	void releaseBuf(IrisBuf *b, uint32_t iova, uint32_t alloc);
	void iovaFree(uint32_t iova, uint32_t bytes);
	bool streamEnsureRunning(void);
	IOReturn streamDecode(IrisStream *s, IOMemoryDescriptor *desc, const void *data, uint32_t len, int64_t pts);
	IOReturn streamFrame(IrisStream *s, uint32_t waitMs, IOMemoryDescriptor *desc, void *out, uint32_t capacity, uint64_t *result);
	IOReturn streamDrain(IrisStream *s, uint32_t waitMs);
	IOReturn streamOpen(void *owner, uint32_t codec, uint32_t width, uint32_t height, uint32_t flags, uint64_t *handle);
	void streamCloseOne(IrisStream *s);
	void streamShutdown(void);
	void streamArmIdle(void);
	static void streamIdle(thread_call_param_t self, thread_call_param_t);
	void streamInfo(uint64_t *result);

	IOService *fProvider;
	IrisBackend *fChip;
	IOLock *fHwLock;                // one caller at a time touches the hardware and the sessions
	IOLock *fLock;                  // queues, session state, interrupt hand-off
	IOLock *fReportLock;
	bool fSysctl;

	// the report, machdep.pdiris_report
	char *fReport;
	uint32_t fReportLen;
	bool fDefer;
	char *fDeferred;
	uint32_t fDeferredLen;

	// the system SMMU the matched node's iommus entry names, and the codec's stream on it
	IOMemoryMap *fSmmuMap;
	volatile uint8_t *fSmmu;
	uint64_t fSmmuPhys;
	uint32_t fStreamId, fStreamMask;
	bool fSmmuOn;
	int fSmr, fBank;
	uint32_t fSavedSmr, fSavedS2cr, fSavedCbar, fSavedCba2r, fSavedCb[6];
	uint64_t fSavedTtbr, fSavedTtbr1;
	IrisBuf fTables;
	uint32_t fNextTable;

	// the interrupt
	IOWorkLoop *fWorkLoop;
	IOInterruptEventSource *fInterrupt;
	bool fIrqLive;
	int fEvent;                     // the address the waiter sleeps on

	// the sessions
	IrisStream *fDecs;
	uint32_t fHandles;
	bool fStopping;                 // stop() has begun: no session opens, no idle suspend is armed
	bool fRouted;                   // the SMMU route is held
	thread_call_t fIdleCall;
	uint32_t fIovaFloor, fIovaUnits;
	uint8_t *fIovaMap;              // a bit per 64 KB of the backend's window
	IrisHeld *fHeld;                // streamHoldBufs' buffers, still mapped
	uint32_t fHeldCount;
	uint64_t fHeldBytes;
};

#endif
