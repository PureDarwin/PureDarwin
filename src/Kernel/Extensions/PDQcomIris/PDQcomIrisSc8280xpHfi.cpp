// PDQcomIrisSc8280xpHfi.cpp - sc8280xp backend: the shared queues, the boot handshake, the packets and their routing (spec 4, 5)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <kern/clock.h>

#include "PDQcomIrisSc8280xp.h"
#include "PDQcomIrisProto.h"

// the codec block's registers for the queues, offsets from 0x0aa00000 (spec 4.4, 4.5, 8, 9)
enum {
	kRegIrqAck = 0xa001c,           // W 1: interrupt acknowledge
	kRegA0048 = 0xa0048,            // W 1 at boot
	kRegStatus = 0xa004c,           // 0 while booting, 0x40000001 running, 0x101 ready for power collapse
	kRegA0050 = 0xa0050,            // W 1
	kRegTable = 0xa0054,            // queue table IOVA
	kRegStart = 0xa0058,            // W 1: [INFER] starts the firmware's own boot
	kRegSide = 0xa005c,             // side page IOVA
	kRegShared = 0xa0064,           // start of the host-shared address range
	kRegSharedSize = 0xa0068,
	kRegA0148 = 0xa0148,            // W 1 after the handshake
	kRegDoorbell = 0xa0150,         // W 1: queue 0 has a new packet
	kRegA0160 = 0xa0160,            // W 3, 2, 0 after the handshake
	kRegA0168 = 0xa0168,            // W 0 at boot and resume
	kRegIrqStatus = 0xb000c,        // read 0x4 at every interrupt
	kRegC0010 = 0xc0010,            // read 1 around power collapse

	kStatusRunning = 0x40000001,
	kStatusCollapse = 0x00000101,

	kCcSwMvs0 = 0xd18,              // video clock controller, spec 4.4: bit 1 set after the handshake
};

// spec 4.1: the addresses the observed driver used in both boots
enum {
	kQueueIova = 0xdfc00000,
	kQueueBytes = 0x00301000,
	kSideIova = 0xdfbff000,
	kSharedBytes = 0x00400000,
	kTableBytes = 0x1c8,            // spec 4.2: 0x120 + 3 x 0x38
	kQueueHeader0 = 0x120,
	kQueueHeaderBytes = 0x38,
	kRingBytes = kScRingWords * 4,
	kHdrRead = 12,                  // spec 4.3: word 12 the read index, word 13 the write index, in words
	kHdrWrite = 13,
};

enum {
	kResponseMs = 2000,
};

static inline volatile uint32_t *
queueHeader(IrisBuf *q, uint32_t n)
{
	return (volatile uint32_t *)(q->va + kQueueHeader0 + n * kQueueHeaderBytes);
}

static inline volatile uint32_t *
queueRing(IrisBuf *q, uint32_t n)
{
	return (volatile uint32_t *)(q->va + kTableBytes + n * kRingBytes);
}

// spec 4.3.1: indices are word offsets kept modulo the ring size, and a packet that does not fit
// before the end goes on from word 0
static inline uint32_t
ringAt(uint32_t index, uint32_t k)
{
	return (index + k) % kScRingWords;
}

// the words between the read and the write index. The writer leaves at least one word free, so equal
// indices always mean empty: what either side does with a full ring is not in the spec (4.3.1)
static inline uint32_t
ringUsed(uint32_t rd, uint32_t wr)
{
	return (wr + kScRingWords - rd) % kScRingWords;
}

// spec 4.1: the queue region and the side page, at the addresses the observed driver used
bool
IrisSc8280xp::queuesCreate(void)
{
	if (fQueue.va != NULL)
		return true;
	if (!fCore->allocBuf(&fQueue, kQueueBytes, kQueueIova) || !fCore->allocBuf(&fSide, 0x1000, kSideIova)) {
		say("no memory for the queues");
		fCore->freeBuf(&fQueue);
		fCore->freeBuf(&fSide);
		return false;
	}
	fQueuesFresh = true;
	return true;
}

// spec 4.2 and 4.3, word for word. The two words at +0x18 differed between boots and are left 0
void
IrisSc8280xp::queuesInit(void)
{
	volatile uint32_t *q = (volatile uint32_t *)fQueue.va;
	static const char name[16] = "iris-hfi-queues";

	for (uint32_t i = 0; i < fQueue.alloc / 4; i++)
		q[i] = 0;
	q[0] = 0;
	q[1] = kTableBytes;
	q[2] = kQueueHeader0;
	q[3] = kQueueHeaderBytes;
	q[4] = 3;
	q[5] = 3;
	for (uint32_t i = 0; i < sizeof(name); i++)
		fQueue.va[0x20 + i] = (uint8_t)name[i];
	for (uint32_t n = 0; n < 3; n++) {
		volatile uint32_t *h = queueHeader(&fQueue, n);

		h[0] = 1;
		h[1] = kQueueIova + kTableBytes + n * kRingBytes;
		h[2] = 0x01010000 + n;
		h[3] = kScRingWords;
		h[6] = 1;
		h[7] = 1;
		h[8] = n < 2 ? 1 : 0;
		h[kHdrRead] = 0;
		h[kHdrWrite] = 0;
	}
	// spec 4.1: after boot the side page held 0x00001000 and then text. Who writes the first word was
	// not established. it is put there as it was seen, the rest is zero
	volatile uint32_t *side = (volatile uint32_t *)fSide.va;
	for (uint32_t i = 0; i < 0x1000 / 4; i++)
		side[i] = 0;
	side[0] = 0x00001000;
	__asm__ volatile ("dsb sy" ::: "memory");
}

void
IrisSc8280xp::sidePageText(char *out, uint32_t len)
{
	uint32_t n = 0;

	for (uint32_t i = 4; fSide.va != NULL && i < 0x1000 && n + 1 < len; i++) {
		uint8_t c = fSide.va[i];

		if (c == 0)
			break;
		out[n++] = (c >= 0x20 && c < 0x7f) ? (char)c : '.';
	}
	out[n] = 0;
}

// every packet, complete, in the form of observations/pk-h264-640x360.txt: milliseconds since the
// first of the sessions open together started, the queue (0 host to firmware, 1 firmware to host), bytes, type, words.
// A message longer than 64 words (only the capability answer is) is cut there
void
IrisSc8280xp::logPacket(uint32_t queue, const uint32_t *w, uint32_t words, uint32_t bytes)
{
	char text[1100];
	uint64_t now;
	int at;

	clock_get_uptime(&now);
	absolutetime_to_nanoseconds(now, &now);
	now -= fLogStartNs;
	at = snprintf(text, sizeof(text), "pk %llu.%03llu %u %u %08x", now / 1000000, (now / 1000) % 1000, queue, bytes,
	    words > 1 ? w[1] : 0);
	for (uint32_t i = 2; i < words && i < 64 && at < (int)sizeof(text) - 12; i++)
		at += snprintf(text + at, sizeof(text) - (size_t)at, " %x", w[i]);
	if (words > 64)
		snprintf(text + at, sizeof(text) - (size_t)at, " ...");
	fCore->sayLine(text, false);    // the report only: the console would be flooded
}

// the three queue headers' read and write indices (spec 4.3 words 12 and 13)
void
IrisSc8280xp::logQueues(void)
{
	if (fQueue.va == NULL)
		return;
	for (uint32_t n = 0; n < 3; n++) {
		volatile uint32_t *h = queueHeader(&fQueue, n);

		say("  queue %u: read index 0x%x, write index 0x%x (words 6 to 8: %x %x %x)", n, h[kHdrRead], h[kHdrWrite], h[6], h[7], h[8]);
	}
}

// spec 4.5: read 0x0aab000c, write 1 to 0x0aaa001c. Called from the core's interrupt handler with
// its queue lock held. the queue is drained by the waiting thread
void
IrisSc8280xp::interrupt(void)
{
	uint32_t st = irisRd(fCodec, kRegIrqStatus);

	irisWr(fCodec, kRegIrqAck, 1);
	fIrqCount++;
	if (st != 0x4)
		fIrqOdd = st;
}

// messages taken in for the core's waits, with its queue lock held
void
IrisSc8280xp::poll(void)
{
	drain();
}

// spec 4.4, in order
bool
IrisSc8280xp::bootHandshake(bool resume)
{
	uint32_t v = 0, irqA = 0, fsrA = 0, irqB = 0, fsrB = 0;
	int64_t r = 0;

	say("boot: %sannouncing the queues", resume ? "secure call 0x4200010a(1, 0), then at once " : "");
	// spec 7: on a resume the test equipment made the secure call and wrote the first of these
	// registers 1 us later (observations/dec.regs.txt, 70.538152 and 70.538153). Tried makiing the call
	// a whole journaled stage earlier, seconds before the writes, and the firmware then never came up
	// and the codec's stream faulted reading address 0 (spec 14.9). [INFER] the call lets the firmware
	// run again and it must find the queue registers written. so nothing, not even a log line, goes
	// between the call and the writes
	if (resume) {
		// two reads on each side of the call, printed afterwards
		irqA = irisRd(fCodec, kRegIrqStatus);
		fsrA = fCore->smmuFsr();
		clock_get_uptime(&fTsCall);
		r = firmwareStateCall(1);
		clock_get_uptime(&fTsCallDone);
		irqB = irisRd(fCodec, kRegIrqStatus);
		fsrB = fCore->smmuFsr();
	}
	irisWr(fCodec, kRegShared, kQueueIova);
	irisWr(fCodec, kRegSharedSize, kSharedBytes);
	irisWr(fCodec, kRegTable, kQueueIova);
	irisWr(fCodec, kRegA0050, 1);
	irisWr(fCodec, kRegSide, kSideIova);
	irisWr(fCodec, kRegA0048, 1);
	irisWr(fCodec, kRegStart, 1);
	if (resume) {
		uint64_t a, b, c;

		clock_get_uptime(&fTsStart);
		// the sequence is over: the stored lines come out, then its timing (spec 7: 41 us from the
		// switch write to the call on the test equipment)
		fCore->deferSay(false);
		absolutetime_to_nanoseconds(fTsCall - fTsSwitch, &a);
		absolutetime_to_nanoseconds(fTsCallDone - fTsSwitch, &b);
		absolutetime_to_nanoseconds(fTsStart - fTsSwitch, &c);
		say("  resume timing from the 0x0abf0d18 switch-on write: secure call entered at %llu us, returned at %llu us, 0x0aaa0058 written at %llu us",
		    a / 1000, b / 1000, c / 1000);
		say("  resume: before the secure call 0x0aab000c read 0x%08x and the bank's fsr 0x%08x. after it returned 0x%08x and 0x%08x",
		    irqA, fsrA, irqB, fsrB);
		say("  secure call 0x4200010a(1, 0) returned %lld", r);
		if (r != 0)
			return false;
	}
	// spec 14.5: the register passes through 0x00000001, so the wait is for 0x40000001 itself, not
	// for the first non-zero value. 11.2 ms at first boot and 170 us at resume on the test equipment,
	// polled every 100 us there. two seconds at most here. Each distinct value is reported with the
	// time since the write of 0x0aaa0058
	{
		uint64_t t0, now;
		uint32_t seen = 0xffffffff, lines = 0;

		clock_get_uptime(&t0);
		say("  boot: 0x0aab000c reads 0x%08x at the first poll", irisRd(fCodec, kRegIrqStatus));
		for (uint32_t us = 0; us < 2000000;) {
			v = irisRd(fCodec, kRegStatus);
			if (v != seen && lines < 16) {
				clock_get_uptime(&now);
				absolutetime_to_nanoseconds(now - t0, &now);
				say("  boot: 0x0aaa004c reads 0x%08x at %llu us", v, now / 1000);
				seen = v;
				lines++;
			}
			if (v == kStatusRunning)
				break;
			if (us < 20000) {
				IODelay(100);
				us += 100;
			} else {
				IOSleep(1);
				us += 1000;
			}
		}
		say("  boot: 0x0aab000c reads 0x%08x, %u interrupts taken so far (the interrupt is enabled after the handshake)",
		    irisRd(fCodec, kRegIrqStatus), fIrqCount);
	}
	if (v != kStatusRunning) {
		say("boot: 0x0aaa004c reads 0x%08x, not 0x40000001 after 2 s: the firmware did not start", v);
		say("  boot: read back 0x0aaa0054 0x%08x, 0x0aaa005c 0x%08x, 0x0aaa0064 0x%08x, 0x0aaa0068 0x%08x",
		    irisRd(fCodec, kRegTable), irisRd(fCodec, kRegSide), irisRd(fCodec, kRegShared), irisRd(fCodec, kRegSharedSize));
		say("  boot: 0x0aae0004 reads 0x%08x, 0x0aab0060 reads 0x%08x, 0x0aac0010 reads 0x%08x", irisRd(fCodec, 0xe0004),
		    irisRd(fCodec, 0xb0060), irisRd(fCodec, kRegC0010));
		return false;
	}
	irisWr(fCodec, kRegA0148, 1);
	irisWr(fCodec, kRegA0168, 0);
	irisWr(fCodec, kRegA0160, 3);
	irisWr(fCodec, kRegA0160, 2);
	irisWr(fCodec, kRegA0160, 0);
	v = irisRd(fCc, kCcSwMvs0);
	irisWr(fCc, kCcSwMvs0, v | (1u << 1));
	fFwRunning = true;
	fCore->startInterrupt();
	say("boot: firmware running");
	return true;
}

// spec 8, up to the secure call: the command, the two reads, the doorbell, then 0x101
bool
IrisSc8280xp::suspendHandshake(void)
{
	uint32_t v = 0, c = 0;
	bool ok;

	fCore->lockQueues();
	drain();
	fCore->unlockQueues();

	// the packet goes in without its doorbell, which the capture shows after the two reads
	volatile uint32_t *h = queueHeader(&fQueue, 0);
	volatile uint32_t *ring = queueRing(&fQueue, 0);
	uint32_t wr = h[kHdrWrite], rd = h[kHdrRead];
	if (wr >= kScRingWords || rd >= kScRingWords || ringUsed(rd, wr) + 2 >= kScRingWords) {
		say("suspend: queue 0 indices read 0x%x, write 0x%x leave no room for the command", rd, wr);
		return false;
	}
	ring[wr] = 8;
	ring[ringAt(wr, 1)] = kCmdSysCollapse;
	__asm__ volatile ("dsb sy" ::: "memory");
	h[kHdrWrite] = ringAt(wr, 2);
	__asm__ volatile ("dsb sy" ::: "memory");

	ok = irisPoll(fCodec, kRegStatus, 0xffffffff, kStatusRunning, 100000, &v) &&
	    irisPoll(fCodec, kRegC0010, 0xffffffff, 1, 100000, &c);
	say("suspend: before the doorbell 0x0aaa004c reads 0x%08x, 0x0aac0010 reads 0x%x", v, c);
	irisWr(fCodec, kRegDoorbell, 1);
	if (ok) {
		for (uint32_t ms = 0; ms < 1000; ms++) {
			v = irisRd(fCodec, kRegStatus);
			if (v == kStatusCollapse)
				break;
			IOSleep(1);
		}
		ok = v == kStatusCollapse;
	}
	c = irisRd(fCodec, kRegC0010);
	if (!ok)
		say("suspend: the firmware did not get ready for power collapse (0x0aaa004c 0x%08x, 0x0aac0010 0x%x)", v, c);
	else
		say("suspend: power collapse command answered, 0x0aaa004c reads 0x%08x, 0x0aac0010 reads 0x%x", v, c);
	return ok;
}

// spec 4.3 and 5: the packet is copied at the write index, split across the ring's end if it does
// not fit before it (4.3.1), then the index advances by its size in words, modulo the ring. Then the
// doorbell, after every command as the test equipment did whatever queue 0's word 8 read (4.3.2)
bool
IrisSc8280xp::send(uint32_t type, const uint32_t *body, uint32_t bodyWords)
{
	volatile uint32_t *h = queueHeader(&fQueue, 0);
	volatile uint32_t *ring = queueRing(&fQueue, 0);
	uint32_t words = 2 + bodyWords;
	bool ok = false;

	fCore->lockQueues();
	uint32_t wr = h[kHdrWrite], rd = h[kHdrRead];
	if (wr >= kScRingWords || rd >= kScRingWords || ringUsed(rd, wr) + words >= kScRingWords) {
		say("queue 0 indices read 0x%x, write 0x%x: no room for a %u-word packet, not sent (a full ring is not in the spec, 4.3.1)",
		    rd, wr, words);
	} else {
		ring[wr] = words * 4;
		ring[ringAt(wr, 1)] = type;
		for (uint32_t i = 0; i < bodyWords; i++)
			ring[ringAt(wr, 2 + i)] = body[i];
		__asm__ volatile ("dsb sy" ::: "memory");
		h[kHdrWrite] = ringAt(wr, words);
		__asm__ volatile ("dsb sy" ::: "memory");
		irisWr(fCodec, kRegDoorbell, 1);
		fCur->lastSent[0] = words * 4;
		fCur->lastSent[1] = type;
		fCur->lastSent[2] = bodyWords > 0 ? body[0] : 0;
		fCur->lastSent[3] = bodyWords > 1 ? body[1] : 0;
		{
			uint32_t copy[26];
			uint32_t n = words < 26 ? words : 26;

			copy[0] = words * 4;
			copy[1] = type;
			for (uint32_t i = 2; i < n; i++)
				copy[i] = body[i - 2];
			logPacket(0, copy, n, words * 4);
		}
		ok = true;
	}
	fCore->unlockQueues();
	return ok;
}

// spec 5: session packets carry the session id as the third word
bool
IrisSc8280xp::sendSession(uint32_t type, const uint32_t *body, uint32_t bodyWords)
{
	uint32_t w[24];

	if (bodyWords + 1 > sizeof(w) / sizeof(w[0]))
		return false;
	w[0] = fCur->sid;
	for (uint32_t i = 0; i < bodyWords; i++)
		w[1 + i] = body[i];
	return send(type, w, bodyWords + 1);
}

// spec 5.2: 0x00011001, session, 1 (the property count), property, data
bool
IrisSc8280xp::setProperty1(uint32_t prop, const uint32_t *data, uint32_t words)
{
	uint32_t w[16];

	if (words + 2 > sizeof(w) / sizeof(w[0]))
		return false;
	w[0] = 1;
	w[1] = prop;
	for (uint32_t i = 0; i < words; i++)
		w[2 + i] = data[i];
	return sendSession(kCmdSetProperty, w, words + 2);
}

// spec 6.3: the event's properties, by the lengths seen in the captures. The frame size, the crop
// rectangle's size, the buffer count and the 0x01003007 word are kept. the walk stops at the first
// property it does not know. s is the state of the session the event names
void
IrisSc8280xp::handleEvent(ScSession *s, const uint32_t *w, uint32_t words)
{
	static const struct { uint32_t prop, len; } known[] = {
		{ 0x00001001, 3 }, { 0x00001005, 2 }, { 0x01003007, 2 }, { 0x01003009, 1 }, { 0x0100300a, 1 },
		{ 0x01204004, 1 }, { 0x00202001, 8 }, { 0x0700000e, 7 },
	};

	if (words < 6 || w[3] != kEventSequence) {
		s->unknownEvent = true;
		return;
	}
	s->seqChange = true;
	s->events++;
	s->evSecond = w[4];
	uint32_t count = w[5], at = 6;
	for (uint32_t p = 0; p < count && at < words; p++) {
		uint32_t prop = w[at++], len = 0;

		for (uint32_t k = 0; k < sizeof(known) / sizeof(known[0]); k++)
			if (known[k].prop == prop)
				len = known[k].len;
		if (len == 0 || at + len > words)
			break;
		if (prop == 0x00001001) {
			s->evWidth = w[at + 1];
			s->evHeight = w[at + 2];
		} else if (prop == 0x00202001) {
			s->evCount = w[at + 3];
			s->evCountValid = true;
		} else if (prop == 0x0700000e) {
			s->evCropW = w[at + 5];         // [INFER] left, top, then width and height (spec 6.3)
			s->evCropH = w[at + 6];
		} else if (prop == 0x01003007) {
			s->evDepth = w[at + 1];         // 0 for 8-bit streams, 0x20002 for 10-bit ones (spec 6.8)
		}
		at += len;
	}
}

// a failure that is not one session's: the firmware's failure event (spec 6.7, it names no session),
// or queue contents the spec does not describe. Every session's waits end on it
void
IrisSc8280xp::failAll(bool fatal, const uint32_t *w, uint32_t words)
{
	ScSession *all[1] = { &fS };

	for (IrisStream *d = fCore->streams(); ; d = d->next) {
		ScSession *s = d != NULL ? &sc(d)->m : all[0];

		if (fatal) {
			s->fatal = true;
			s->fatalBytes = words * 4;
			for (uint32_t i = 0; i < words && i < 8; i++)
				s->fatalWords[i] = w[i];
		} else {
			s->unknownEvent = true;
		}
		if (d == NULL)
			break;
	}
}

// one message from queue 1, to the session its third word names: spec 5, the queues are shared by
// all sessions and every session message carries the session id. Called with the core's queue lock held
void
IrisSc8280xp::handle(const uint32_t *w, uint32_t bytes)
{
	uint32_t words = bytes / 4, type = w[1];
	ScSession *s = &fS;
	IrisStream *e = NULL;
	ScStream *d = NULL;

	logPacket(1, w, words, bytes);

	// the system messages belong to no session
	if (type == kMsgSysInit) {      // size 3192: status, 0x4d entries, capability data (not decoded)
		fS.sysInitDone = true;
		if (words > 2 && w[2] != 0 && fS.status == 0)
			fS.status = w[2];
		return;
	}
	if (type == kMsgSysProperty) {  // size 144: 1, 6, then the version string
		if (words > 4 && w[2] == 1 && w[3] == 6) {
			uint32_t n = 0;
			const char *t = (const char *)&w[4];

			while (n < bytes - 16 && n + 1 < sizeof(fVersion) && t[n] >= 0x20 && t[n] < 0x7f) {
				fVersion[n] = t[n];
				n++;
			}
			fVersion[n] = 0;
			fS.versionDone = true;
		}
		return;
	}
	// spec 6.7: size 28, words 0xff, 1, 1, 0xdeadbead, 0
	if (type == kMsgEvent && words == 7 && w[2] == 0xff) {
		failAll(true, w, words);
		return;
	}

	uint32_t sid = words > 2 ? w[2] : 0;
	for (e = fCore->streams(); e != NULL && (sc(e)->m.sid != sid || sid == 0); e = e->next)
		;
	d = e != NULL ? sc(e) : NULL;
	if (d == NULL) {
		say("message 0x%08x, %u bytes, for session 0x%08x: no such session", type, bytes, sid);
		return;
	}
	s = &d->m;
	s->lastBytes = bytes;
	for (uint32_t i = 0; i < 16; i++)
		s->last[i] = i < words ? w[i] : 0;

	// spec 5.3: in every "done" message the word after the session id was 0, [INFER] a status
	uint32_t status = words > 3 ? w[3] : 0;

	switch (type) {
	case kMsgEvent:
		handleEvent(s, w, words);
		return;
	case kMsgOpen: s->openDone = true; break;
	case kMsgLoad: s->loadDone = true; break;
	case kMsgStart: s->startDone = true; break;
	case kMsgStop: s->stopDone = true; break;
	case kMsgRelease: s->releaseDone = true; break;
	case kMsgClose: s->closeDone = true; break;
	case kMsgFlush:
		s->flushDone = true;
		s->flushWhat = words > 4 ? w[4] : 0;
		s->flushCount++;
		break;
	case kMsgBufferBack:            // session, 0, 1, IOVA [, 0x20]
		s->released++;
		break;
	case kMsgInput: {               // session, 0 (status), bytes consumed, 0, buffer index, IOVA, ...
		for (uint32_t i = 0; words > 7 && i < kScInputBufs; i++)
			if (d->input[i] != NULL && d->input[i]->iova == w[7])
				s->inputBusy &= ~(1u << i);
		// the end-of-stream marker's own answer carried status 0x01001005 in some captures and 0 in
		// others (spec 14.6): it is not a failure
		if (words > 7 && w[7] == kEosIova)
			return;
		break;
	}
	case kMsgOutput:                // its word after the session id is the stream, not a status
		streamOutput(d, w, words);
		return;
	default:
		say("message 0x%08x, %u bytes: not a type the spec lists", type, bytes);
		return;
	}
	if (status != 0 && s->status == 0) {
		s->status = status;
		say("message 0x%08x for session 0x%08x carries status 0x%x", type, sid, status);
	}
}

// spec 4.5: drain queue 1 until the read index equals the write index, one packet at a time, each
// read modulo the ring (4.3.1) and the read index moved past it before the next. Everything read from
// the shared memory is checked before it is used. Called with the core's queue lock held
bool
IrisSc8280xp::drain(void)
{
	volatile uint32_t *h = queueHeader(&fQueue, 1);
	volatile uint32_t *ring = queueRing(&fQueue, 1);

	for (;;) {
		uint32_t rd = h[kHdrRead], wr = h[kHdrWrite];

		if (rd == wr)
			return true;
		// spec 4.3.1: no index was ever 0x40000 or more
		if (wr >= kScRingWords || rd >= kScRingWords) {
			say("queue 1 indices read 0x%x, write 0x%x: outside the ring", rd, wr);
			failAll(false, NULL, 0);
			return false;
		}
		uint32_t bytes = ring[rd], words = bytes / 4;
		if (bytes < 8 || (bytes & 3) != 0 || words > ringUsed(rd, wr)) {
			say("queue 1 packet of %u bytes at index 0x%x, write index 0x%x: not a packet", bytes, rd, wr);
			failAll(false, NULL, 0);
			h[kHdrRead] = wr;
			return false;
		}
		uint32_t copy = words < kScMaxPacketWords ? words : kScMaxPacketWords;
		for (uint32_t i = 0; i < copy; i++)
			fPacket[i] = ring[ringAt(rd, i)];
		fPacket[0] = copy * 4;
		h[kHdrRead] = ringAt(rd, words);
		__asm__ volatile ("dsb sy" ::: "memory");
		handle(fPacket, copy * 4);
	}
}

// spec 5.1. System init is the first packet after boot. The capture shows three doorbells at boot
// for the three system commands. their order is taken from the spec's table (init, the version
// query, then 0x00010005), which the spec does not state outright. After a resume only 0x00010005
bool
IrisSc8280xp::systemStart(bool firstBoot)
{
	static const uint32_t init[1] = { 1 }, get[2] = { 1, 6 }, five[3] = { 1, 5, 1 };

	if (firstBoot) {
		if (!send(kCmdSysInit, init, 1) || !fCore->waitFor(&fS.sysInitDone, kResponseMs, "system init"))
			return false;
		if (!send(kCmdSysGet, get, 2) || !fCore->waitFor(&fS.versionDone, kResponseMs, "firmware version"))
			return false;
		say("firmware version: %s", fVersion);
		fFwBooted = true;
	}
	return send(kCmdSys5, five, 3);
}

// spec 5.2: 0x00011002, session, type, size, 0, size, 1, IOVA
bool
IrisSc8280xp::giveInternal(uint32_t type, IrisBuf *b)
{
	const uint32_t w[6] = { type, b->size, 0, b->size, 1, b->iova };

	return sendSession(kCmdGiveBuffer, w, 6);
}

// spec 5.2: 0x0021100b, session, type, size, 0, 1, 1, IOVA
bool
IrisSc8280xp::takeInternal(uint32_t type, IrisBuf *b)
{
	const uint32_t w[6] = { type, b->size, 0, 1, 1, b->iova };

	return sendSession(kCmdTakeBuffer, w, 6);
}

// spec 5.5: 0x00211005, session, stream, 0, buffer size, 0, buffer index, IOVA, 0, 0
bool
IrisSc8280xp::queueOutput(uint32_t stream, uint32_t index, IrisBuf *b)
{
	const uint32_t w[8] = { stream, 0, b->size, 0, index, b->iova, 0, 0 };

	return sendSession(kCmdOutput, w, 8);
}
