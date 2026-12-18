// PDQcomIrisSc8280xp.h - the sc8280xp's video block (thinkpad x13s) as a PDQcomIris backend
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Clean room from spec/iris-sc8280xp-decode.md ("spec N" below), under PDDRMmsm/spec/README.md

#ifndef PDQCOMIRISSC8280XP_H
#define PDQCOMIRISSC8280XP_H

#include "PDQcomIris.h"

// spec 4.3: one ring is 0x40000 32-bit words
enum {
	kScRingWords = 0x00040000,
	kScMaxPacketWords = 1024,       // the largest message seen is 3192 bytes (spec 5.1)
	kScInputBufs = 4,
	kScMaxStream0 = 32,             // spec 6.3: the event asked for 32 for VP9
	kScStream1Bufs = 20,            // spec 5.5: 20 stream 1 buffers were queued
	// the codec's addresses for the decoder's session buffers, below the queues. The test equipment's
	// went from 0xdf000000 down to 0xcd7c0000 (observations/tl-*.txt)
	kScIovaFloor = 0xc0000000,
	kScIovaTop = 0xdfb00000,
};

// powerStep's numbers: 1 and 2 are spec 2.0's bus clocks, then spec 2.1, 2.2 with 2.3, and 8
enum {
	kStepBusFirst = 1,
	kStepBusLast = 2,
	kStepInitFirst = 3,
	kStepInitLast = 9,
	kStepUpFirst = 10,
	kStepBusReset = 13,             // spec 2.2 step 4a, added in spec 2.11
	kStepUpLast = 22,
	kStepDownFirst = 23,
	kStepDownLast = 33,
};

// what one firmware session has seen so far, filled in as messages are drained. the system packets
// have one of their own
struct ScSession {
	uint32_t sid;
	bool sysInitDone, versionDone;
	bool openDone, loadDone, startDone, stopDone, releaseDone, closeDone, flushDone;
	uint32_t status;                // the first nonzero status word of a "done" message
	uint32_t flushWhat;
	uint32_t flushCount;            // flush acknowledgements (0x00221006) so far
	bool seqChange;
	uint32_t evSecond, evWidth, evHeight, evCount;
	uint32_t evCropW, evCropH, evDepth, events;
	bool evCountValid;
	bool fatal;                     // spec 6.7
	uint32_t fatalWords[8];
	uint32_t fatalBytes;
	bool unknownEvent;
	// an answer this driver will not take for this session, from a firmware that is answering: the
	// session alone is ended (streamRefuse), the firmware is not restarted
	const char *refused;
	uint32_t released;              // internal buffers handed back (0x0022100c)
	uint32_t inputBusy;             // bit per input buffer
	uint32_t flushReturned;         // output buffers back empty, either stream
	uint32_t s0Returned;            // of them, stream 0 buffers
	uint32_t last[16];              // the last packet received
	uint32_t lastBytes;
	uint32_t lastSent[4];
};

// a stream 1 buffer is with the host, with the firmware, or holds a frame the client has not fetched
enum { kS1Host, kS1Queued, kS1Ready };

// what this backend keeps for one decode session (IrisStream::chip). The buffers are the core's,
// in the session's IrisStream
struct ScStream {
	IrisStream *s;
	ScSession m;                    // its messages, by the session id in m.sid
	uint32_t annW, annH;            // the size the property block announces before the stream's own
	bool configured, eosSent, eosSeen;
	uint64_t eosAt;
	uint32_t w, h, stride, sliceH;  // from the sequence change
	uint32_t codedW, codedH;        // its frame size, which the crop w x h may be smaller than
	IrisBuf *b5, *b6, *b7;
	IrisBuf *input[kScInputBufs];
	IrisBuf *stream1[kScStream1Bufs];
	uint8_t s1State[kScStream1Bufs];
	IrisBuf *stream0[kScMaxStream0];
	uint32_t count0;
	uint32_t gen;                   // the output buffers' generation: one more at each size change (spec 6.7.2)
	uint32_t evHandled;             // sequence-change events acted on
};

class IrisSc8280xp : public IrisBackend
{
	OSDeclareDefaultStructors(IrisSc8280xp);

public:
	static IrisBackend *make(void);

	// IrisBackend
	bool attach(PDQcomIris *core, IOService *provider) APPLE_KEXT_OVERRIDE;
	void detach(void) APPLE_KEXT_OVERRIDE;
	uint32_t codecs(void) APPLE_KEXT_OVERRIDE;
	uint32_t codecsPassed(void) APPLE_KEXT_OVERRIDE;
	void maxSize(uint32_t *lng, uint32_t *shrt) APPLE_KEXT_OVERRIDE;
	bool openAllowed(uint32_t codec, uint32_t w, uint32_t h, uint32_t flags) APPLE_KEXT_OVERRIDE;
	uint32_t inputLimit(uint32_t codec) APPLE_KEXT_OVERRIDE;
	void iovaWindow(uint32_t *floor, uint32_t *top) APPLE_KEXT_OVERRIDE;
	bool prepare(void) APPLE_KEXT_OVERRIDE;
	bool start(bool freshRoute) APPLE_KEXT_OVERRIDE;
	bool running(void) APPLE_KEXT_OVERRIDE;
	void suspend(void) APPLE_KEXT_OVERRIDE;
	void restart(void) APPLE_KEXT_OVERRIDE;
	void reportFailure(void) APPLE_KEXT_OVERRIDE;
	void interrupt(void) APPLE_KEXT_OVERRIDE;
	void poll(void) APPLE_KEXT_OVERRIDE;
	void setCurrent(IrisStream *s) APPLE_KEXT_OVERRIDE;
	bool aborted(void) APPLE_KEXT_OVERRIDE;
	void explainWait(const char *what, uint32_t ms) APPLE_KEXT_OVERRIDE;
	bool streamCreate(IrisStream *s) APPLE_KEXT_OVERRIDE;
	void streamDestroy(IrisStream *s) APPLE_KEXT_OVERRIDE;
	void streamBuffersGone(IrisStream *s) APPLE_KEXT_OVERRIDE;
	uint32_t streamId(IrisStream *s) APPLE_KEXT_OVERRIDE;
	bool streamBegin(IrisStream *s) APPLE_KEXT_OVERRIDE;
	IOReturn streamInput(IrisStream *s, IOMemoryDescriptor *desc, const void *data, uint32_t len, int64_t pts) APPLE_KEXT_OVERRIDE;
	bool streamPump(IrisStream *s, bool configure) APPLE_KEXT_OVERRIDE;
	IOReturn streamDrain(IrisStream *s, uint32_t waitMs) APPLE_KEXT_OVERRIDE;
	bool streamFinish(IrisStream *s) APPLE_KEXT_OVERRIDE;
	bool streamRefuseDrain(IrisStream *e);
	bool streamHealthy(IrisStream *s) APPLE_KEXT_OVERRIDE;
	bool frameDone(IrisStream *s, IrisFrame *f, bool discard) APPLE_KEXT_OVERRIDE;

private:
	void say(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
	static ScStream *sc(IrisStream *s) { return (ScStream *)s->chip; }

	// PDQcomIrisSc8280xpPower.cpp: spec 2, 3, 8
	bool powerStep(uint32_t n);
	void pllConfig(uint32_t b, uint32_t l, uint32_t frac, uint32_t mode, uint32_t on);
	bool powerUp(void);
	void powerDown(void);
	bool switchOn(uint32_t reg, const char *name);
	bool parkSource(uint32_t cmd, uint32_t cfg);
	bool fwStage(uint32_t part);
	void fwFree(void);
	bool firmwareState(uint32_t state);
	bool firmwareShutdown(void);
	int64_t firmwareStateCall(uint32_t state);
	bool readFirmwareFile(uint8_t **data, uint32_t *size);

	// PDQcomIrisSc8280xpHfi.cpp: spec 4, 5
	bool queuesCreate(void);
	void queuesInit(void);
	bool bootHandshake(bool resume);
	bool suspendHandshake(void);
	bool send(uint32_t type, const uint32_t *body, uint32_t bodyWords);
	bool sendSession(uint32_t type, const uint32_t *body, uint32_t bodyWords);
	bool setProperty1(uint32_t prop, const uint32_t *data, uint32_t words);
	bool drain(void);
	void handle(const uint32_t *w, uint32_t bytes);
	void handleEvent(ScSession *m, const uint32_t *w, uint32_t words);
	void failAll(bool fatal, const uint32_t *w, uint32_t words);
	bool systemStart(bool firstBoot);
	bool giveInternal(uint32_t type, IrisBuf *b);
	bool takeInternal(uint32_t type, IrisBuf *b);
	bool queueOutput(uint32_t stream, uint32_t index, IrisBuf *b);
	void sidePageText(char *out, uint32_t len);
	void logPacket(uint32_t queue, const uint32_t *w, uint32_t words, uint32_t bytes);
	void logQueues(void);

	// PDQcomIrisSc8280xpStream.cpp: spec 5, 6
	bool streamConfigure(ScStream *d, bool afterEvent, uint32_t w, uint32_t h, uint32_t count3);
	bool streamReconfigure(ScStream *d, bool midStream = false);
	void streamOutput(ScStream *d, const uint32_t *w, uint32_t words);
	bool streamPoll(ScStream *d);

	PDQcomIris *fCore;
	IOService *fProvider;

	// registers
	IOMemoryMap *fCodecMap, *fCcMap, *fGccMap;
	volatile uint8_t *fCodec, *fCc;
	volatile uint8_t *fGcc;         // the global clock controller page at 0x00128000. 0x00128010 is spec 2.2 step 6
	uint64_t fFwPhys, fFwSize;      // the reserved region of spec 1

	// power state, so a failed step undoes only what was done
	bool fCcInit;
	uint32_t fPll0Mode, fPll0On;    // what steps 1 and 2 read
	bool fSw0c, fAxi, fPll, fSrc, fClk0c, fSw0, fClk0, fCodecOn;
	bool fFwLoaded;                 // the image calls of spec 3 succeeded, once per boot
	bool fFwActive;                 // released or resumed, and not yet told to suspend (spec 7, 8)
	bool fFwBooted;                 // system init has been answered since the image was loaded
	bool fFwRunning;                // the boot handshake of spec 4.4 succeeded since power-up
	bool fQueuesFresh;              // the queue region must be zeroed and laid out again
	bool fFwSuspect;                // the firmware was restarted after a failure and has not answered since (spec 6.7.1)
	bool fFwInit;                   // 0x42000201 succeeded since the last 0x42000206
	uint8_t *fFwData;               // the firmware file between the parts of fwStage
	uint32_t fFwDataSize, fFwPhoff, fFwPhnum;
	uint64_t fFwMinPa;
	uint64_t fTsSwitch, fTsCall, fTsCallDone, fTsStart;     // the resume sequence's timestamps

	// queues
	IrisBuf fQueue, fSide;
	bool fQueueMapped;
	uint32_t fIrqCount, fIrqOdd;
	uint32_t *fPacket;              // kScMaxPacketWords, a copy of the message being handled

	// the system packets, and the session the code now running sends for and waits on
	ScSession fS;
	ScSession *fCur;
	uint32_t fSessions;
	uint64_t fLogStartNs;           // the packet log's time zero
	char fVersion[136];
};

#endif
