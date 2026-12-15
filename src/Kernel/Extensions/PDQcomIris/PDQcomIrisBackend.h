// PDQcomIrisBackend.h - what the decoder's core and a chip's backend say to each other
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDQCOMIRISBACKEND_H
#define PDQCOMIRISBACKEND_H

#include <libkern/c++/OSObject.h>
#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>

class PDQcomIris;

enum {
	kIrisStreamBufs = 96,           // the buffers one session may hold, every kind together
	kIrisReady = 40,                // decoded pictures waiting to be fetched
	kIrisMaxSessions = 8,           // open together, every client counted: each pins contiguous memory
	kIrisStamps = 64,               // the tags a session remembers with their client timestamps
};

// what waitOn waits for: a flag set, a counter at least a value, a word different from a value
enum { kWaitFlag, kWaitAtLeast, kWaitNotEqual };

// one piece of memory the codec reaches through the SMMU
struct IrisBuf {
	IOBufferMemoryDescriptor *bmd;
	IOMemoryDescriptor *desc;
	IOMemoryMap *map;
	volatile uint8_t *va;           // the cpu's uncached (write-combined) view
	uint64_t phys;
	uint32_t iova;
	uint32_t size;                  // the size the firmware is told
	uint32_t alloc;                 // what is allocated and mapped, a multiple of 4096
};

// one decoded picture, NV12: width x height luma bytes at yOffset and (height + 1) / 2 rows of
// interleaved CbCr at uvOffset, both with stride bytes per row. slot and gen are the backend's: which
// of its buffers this is and under which configuration it was given to the hardware
struct IrisFrame {
	IrisBuf *b;
	uint32_t tag;                   // the tag of the input it was decoded from
	uint32_t width, height;
	uint32_t yOffset, uvOffset, stride;
	uint32_t filled;                // the bytes the hardware reported
	uint32_t slot, gen;
};

// one decode session of a client
struct IrisStream {
	IrisStream *next;
	void *owner;                    // the user client it belongs to
	uint32_t handle;
	uint32_t codec;                 // kPDIrisCodec*
	uint32_t flags;                 // kPDIrisOpen*
	uint32_t annW, annH;            // the size the client announced, 0 if none
	bool failed;                    // every call returns an error from now on
	bool open;                      // a hardware session exists (the backend sets it)
	bool ended;                     // its end of stream is complete: the next access unit starts a new one
	IrisBuf bufs[kIrisStreamBufs];
	uint32_t numBufs;
	IrisFrame ready[kIrisReady];
	uint32_t readyHead, readyCount;
	struct { uint32_t tag; int64_t pts; } ts[kIrisStamps];
	uint32_t tsNext;
	uint32_t framesOut, ausIn;
	void *chip;                     // the backend's state for this session
};

// One chip's video block: power, firmware, and the firmware's queues and packets. The core
// (PDQcomIrisCore.cpp) holds clients, sessions, buffers, addresses, the SMMU, the interrupt and the
// idle timer, and picks the backend by the matched node's compatible string (PDQcomIris.cpp)
class IrisBackend : public OSObject
{
	OSDeclareAbstractStructors(IrisBackend);

public:
	// the matched node's resources mapped, nothing touched. false: this backend cannot drive it
	virtual bool attach(PDQcomIris *core, IOService *provider) = 0;
	// the block is down. Everything the backend holds goes
	virtual void detach(void) = 0;

	// what it decodes: codecs (a bit per kPDIrisCodec*), those that have decoded correctly on
	// hardware, the largest picture either way up, whether a session may open with this announced
	// size and these flags, and the largest access unit it takes
	virtual uint32_t codecs(void) = 0;
	virtual uint32_t codecsPassed(void) = 0;
	virtual void maxSize(uint32_t *lng, uint32_t *shrt) = 0;
	virtual bool openAllowed(uint32_t codec, uint32_t w, uint32_t h, uint32_t flags) = 0;
	virtual uint32_t inputLimit(uint32_t codec) = 0;
	// the codec addresses the core hands out for session buffers, [floor, top)
	virtual void iovaWindow(uint32_t *floor, uint32_t *top) = 0;

	// the hardware's resources mapped, no register touched. Done again before every start, a no-op
	// once done. false: nothing more is tried
	virtual bool prepare(void) = 0;
	// the hardware under the sessions. start: running and answering from whatever state it is in.
	// freshRoute says the SMMU route was just made, so nothing is mapped in it yet. a firmware that
	// does not come up is handed to the core's startFailed before false is returned. suspend: the
	// orderly power-down when no session is open. restart: what a failure leaves for the next start.
	// reportFailure: what is known, into the report
	virtual bool start(bool freshRoute) = 0;
	virtual bool running(void) = 0;
	virtual void suspend(void) = 0;
	virtual void restart(void) = 0;
	virtual void reportFailure(void) = 0;

	// in the interrupt handler, with the core's queue lock held
	virtual void interrupt(void) = 0;
	// messages taken in, with the core's queue lock held
	virtual void poll(void) = 0;
	// the session the code now running acts for (NULL: none), and whether a wait for it must stop
	// because a failure was reported. explainWait words why a named wait ended without its condition
	virtual void setCurrent(IrisStream *s) = 0;
	virtual bool aborted(void) = 0;
	virtual void explainWait(const char *what, uint32_t ms) = 0;

	// one session. streamCreate: its state, with the announced size. nothing is sent.
	// streamDestroy: that state freed. streamBuffersGone: the core has freed every buffer of it.
	// streamId: a number for log lines
	virtual bool streamCreate(IrisStream *s) = 0;
	virtual void streamDestroy(IrisStream *s) = 0;
	virtual void streamBuffersGone(IrisStream *s) = 0;
	virtual uint32_t streamId(IrisStream *s) = 0;
	// a hardware session up to taking input (sets s->open). One access unit in, the messages for the
	// session looked at (failures, size changes. with configure also a first configuration that is
	// due), the end of stream (sets s->ended when complete, kIOReturnTimeout while not), the hardware
	// session closed (clears s->open and s->ended, frees its buffers), nothing reported against it
	virtual bool streamBegin(IrisStream *s) = 0;
	virtual IOReturn streamInput(IrisStream *s, IOMemoryDescriptor *desc, const void *data, uint32_t len, int64_t pts) = 0;
	virtual bool streamPump(IrisStream *s, bool configure) = 0;
	virtual IOReturn streamDrain(IrisStream *s, uint32_t waitMs) = 0;
	virtual bool streamFinish(IrisStream *s) = 0;
	virtual bool streamHealthy(IrisStream *s) = 0;
	// a picture the core has taken off the ready queue: fetched by the client, or let go unseen
	// (discard) when the session is closed. Its buffer goes back to the hardware or is freed
	virtual bool frameDone(IrisStream *s, IrisFrame *f, bool discard) = 0;
};

// the device tree, for backends: the first node whose compatible list names want, or whose phandle
// is the one given (want NULL), retained. a node's first reg entry, a physical range mapped uncached
IORegistryEntry *irisFindNode(const char *want, uint32_t phandle);
bool irisNodeReg(IORegistryEntry *e, uint64_t *base, uint64_t *size);
IOMemoryMap *irisMapPhys(uint64_t pa, uint64_t len);

// register access: 32-bit, in order
static inline uint32_t
irisRd(volatile uint8_t *base, uint32_t off)
{
	return *(volatile uint32_t *)(base + off);
}

static inline void
irisWr(volatile uint8_t *base, uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(base + off) = v;
	__asm__ volatile ("dsb sy" ::: "memory");
}

// reads until (value & mask) == want, at most us microseconds. *last gets the final value
bool irisPoll(volatile uint8_t *base, uint32_t off, uint32_t mask, uint32_t want, uint32_t us, uint32_t *last);

#endif
