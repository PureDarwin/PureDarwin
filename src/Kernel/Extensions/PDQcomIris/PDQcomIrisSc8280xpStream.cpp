// PDQcomIrisSc8280xpStream.cpp - sc8280xp backend: one decode session, its buffers and its events (spec 5, 6)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/clock.h>

#include "PDQcomIrisSc8280xp.h"
#include "PDQcomIrisProto.h"
#include "PDQcomIrisUser.h"

enum {
	kResponseMs = 2000,
	kDecodeMs = 5000,
};

// per codec: the word of session open (spec 5.2), internal buffer 5 (spec 6.6), internal buffer 7,
// the input buffer size (spec 5.4) and the type 3 buffer count sent before the sequence change (6.6).
// Internal buffer 7 has no rule. per spec 14.10 every session gets the largest value the sweep table
// (observations/sweep-table.txt) has for the codec among the sizes this driver accepts, up to
// 1920x1088 either way up: H.264 1920x1088, HEVC 1920x1088, VP9 1080x1920
static const struct {
	uint32_t word, buf5, buf7, inputBytes, preCount;
	const char *name;
} kCodecs[4] = {
	{ 0, 0, 0, 0, 0, "none" },
	{ 2, 0x79a00, 0x25eb300, 0x6c0000, 4, "H.264" },
	{ 0x2000, 0x61100, 0x4420700, 0x6c0000, 4, "HEVC" },
	{ 0x4000, 0x8d6f00, 0x83300, 0xd80000, 9, "VP9" },
};

static inline uint32_t
alignUp(uint32_t x, uint32_t n)
{
	return (x + n - 1) / n * n;
}

// spec 6.6, the size rules. w and h are the picture size
static uint32_t
sizeType3(uint32_t w, uint32_t h)
{
	return alignUp(alignUp(w, 128) * alignUp(h, 32) * 3 / 2, 4096);
}

static uint32_t
sizeType2(uint32_t w, uint32_t h)
{
	uint32_t y = alignUp(w, 128) * alignUp(h, 32);
	uint32_t uv = alignUp(w, 128) * alignUp((h + 1) / 2, 32);
	uint32_t yMeta = alignUp(alignUp((w + 31) / 32, 64) * alignUp((h + 7) / 8, 16), 4096);
	uint32_t uvMeta = alignUp(alignUp(((w + 1) / 2 + 15) / 16, 64) * alignUp(((h + 1) / 2 + 7) / 8, 16), 4096);

	return alignUp(alignUp(y, 4096) + alignUp(uv, 4096) + yMeta + uvMeta, 4096);
}

static uint32_t
sizeType6(uint32_t codec, uint32_t w, uint32_t h)
{
	uint32_t area = alignUp(w, 16) * alignUp(h, 16);
	uint32_t v = codec == kPDIrisCodecHEVC ? 4 * alignUp(area * 3 / 2, 512) : 6 * alignUp(area, 512);

	return v > 0x564000 ? v : 0x564000;
}

// spec 6.7.2: after the flushes of a size change, every output buffer the firmware held is back:
// the whole stream 0 set (s0Base is the stream 0 count before the flushes) and every stream 1 buffer
// that was queued
static bool
outputsBack(const ScStream *d, uint32_t s0Base)
{
	if (d->m.s0Returned - s0Base < d->count0)
		return false;
	for (uint32_t i = 0; i < kScStream1Bufs; i++)
		if (d->stream1[i] != NULL && d->s1State[i] == kS1Queued)
			return false;
	return true;
}

static bool
sizeAccepted(uint32_t w, uint32_t h)
{
	uint32_t lng = w > h ? w : h, shrt = w > h ? h : w;

	return lng <= kPDIrisMaxLong && shrt <= kPDIrisMaxShort;
}

// ---- what the core asks: codecs and sizes

uint32_t
IrisSc8280xp::codecs(void)
{
	return (1u << kPDIrisCodecH264) | (1u << kPDIrisCodecHEVC) | (1u << kPDIrisCodecVP9);
}

// all three, up to 1920x1080, passed on the x13s through the user client
uint32_t
IrisSc8280xp::codecsPassed(void)
{
	return (1u << kPDIrisCodecH264) | (1u << kPDIrisCodecHEVC) | (1u << kPDIrisCodecVP9);
}

void
IrisSc8280xp::maxSize(uint32_t *lng, uint32_t *shrt)
{
	*lng = kPDIrisMaxLong;
	*shrt = kPDIrisMaxShort;
}

// spec 6.7: H.264 and HEVC below 320x240 ended in a firmware fatal error on the test equipment
bool
IrisSc8280xp::openAllowed(uint32_t codec, uint32_t w, uint32_t h, uint32_t flags)
{
	return sizeAccepted(w, h) && !(codec != kPDIrisCodecVP9 && (w < 320 || h < 240) && (flags & kPDIrisOpenAnySize) == 0);
}

uint32_t
IrisSc8280xp::inputLimit(uint32_t codec)
{
	return codec >= kPDIrisCodecH264 && codec <= kPDIrisCodecVP9 ? kCodecs[codec].inputBytes : 0;
}

void
IrisSc8280xp::iovaWindow(uint32_t *floor, uint32_t *top)
{
	*floor = kScIovaFloor;
	*top = kScIovaTop;
}

// ---- a session's state

bool
IrisSc8280xp::streamCreate(IrisStream *s)
{
	ScStream *d = IONewZero(ScStream, 1);

	if (d == NULL)
		return false;
	d->s = s;
	// with no announced size the property block still needs one: 1280x720, replaced by the stream's own
	d->annW = s->annW != 0 ? s->annW : 1280;
	d->annH = s->annH != 0 ? s->annH : 720;
	s->chip = d;
	return true;
}

void
IrisSc8280xp::streamDestroy(IrisStream *s)
{
	ScStream *d = sc(s);

	if (d != NULL)
		IODelete(d, ScStream, 1);
	s->chip = NULL;
}

// the core has freed every buffer of the session: none of these point anywhere now
void
IrisSc8280xp::streamBuffersGone(IrisStream *s)
{
	ScStream *d = sc(s);

	if (d == NULL)
		return;
	d->b5 = d->b6 = d->b7 = NULL;
	bzero(d->input, sizeof(d->input));
	bzero(d->stream1, sizeof(d->stream1));
	bzero(d->s1State, sizeof(d->s1State));
	bzero(d->stream0, sizeof(d->stream0));
	d->count0 = 0;
}

uint32_t
IrisSc8280xp::streamId(IrisStream *s)
{
	return sc(s) != NULL ? sc(s)->m.sid : 0;
}

bool
IrisSc8280xp::streamHealthy(IrisStream *s)
{
	ScSession *m = &sc(s)->m;

	return !m->fatal && !m->unknownEvent && m->status == 0;
}

// ---- one session

// spec 6.1 and 6.3: the property block for any stream. w and h are the announced size before the
// sequence change and the stream's own afterwards
bool
IrisSc8280xp::streamConfigure(ScStream *d, bool afterEvent, uint32_t w, uint32_t h, uint32_t count3)
{
	const uint32_t one[1] = { 1 };
	const uint32_t fmt2[2] = { 2, 0x8002 }, fmt3[2] = { 3, 2 };
	const uint32_t planes[10] = { 3, 2, 0x80, 0x2000, 0x20, 0x100, 0x80, 0x2000, 0x10, 0x100 };
	const uint32_t cnt1[3] = { 1, 0x20, 0x20 }, cnt2[3] = { 2, 0x20, 0x20 }, cnt3[3] = { 3, count3, count3 };
	const uint32_t p2[2] = { 2, 0 }, p3[2] = { 3, 1 };
	// the type 1 frame size before the stream is known. The captures have 1280x720 and 1920x1088 for
	// H.264 (640x368 for the 640x360 clip), 1280x736 for HEVC and 1280x720 for VP9: [INFER] the
	// height rounded up to 16 for H.264, to 32 for HEVC and not at all for VP9. Every width seen was
	// a multiple of 32, so the same rounding of the width is an assumption
	const uint32_t a = d->s->codec == kPDIrisCodecH264 ? 16 : d->s->codec == kPDIrisCodecHEVC ? 32 : 1;
	const uint32_t size1[3] = { 1, alignUp(w, a), alignUp(h, a) };
	const uint32_t size3[3] = { 3, alignUp(w, 128), alignUp(h, 32) };          // spec 6.6
	const uint32_t buf2[2] = { 2, sizeType2(w, h) }, buf3[2] = { 3, sizeType3(w, h) };
	// 0x1015 was 2 in the run2 captures and 1 in the sweep and in every PureDarwin session. 1 is kept
	const uint32_t v1015[1] = { 1 }, v1017[1] = { 4 };

	if (!afterEvent && !setProperty1(0x00002002, one, 1))
		return false;
	if (!setProperty1(0x00001003, fmt2, 2) || !setProperty1(0x00001003, fmt3, 2) ||
	    !setProperty1(0x00201002, planes, 10) || !setProperty1(0x00201001, cnt1, 3) ||
	    !setProperty1(0x00201001, cnt2, 3) || !setProperty1(0x00201001, cnt3, 3) ||
	    !setProperty1(0x01003001, p2, 2) || !setProperty1(0x01003001, p3, 2))
		return false;
	if (!afterEvent && !setProperty1(0x00001001, size1, 3))
		return false;
	if (!setProperty1(0x00001001, size3, 3) || !setProperty1(0x0020100c, buf2, 2) || !setProperty1(0x0020100c, buf3, 2))
		return false;
	if (!afterEvent && (!setProperty1(0x00001015, v1015, 1) || !setProperty1(0x00001017, v1017, 1)))
		return false;
	return true;
}

// spec 6.1 and 6.2: a firmware session up to the point where it takes input
bool
IrisSc8280xp::streamBegin(IrisStream *s)
{
	ScStream *d = sc(s);
	const uint32_t open[2] = { 2, kCodecs[s->codec].word };

	bzero(&d->m, sizeof(d->m));
	d->configured = d->eosSent = d->eosSeen = false;
	// the session id is the host's choice, low 12 bits zero (spec 5). one per firmware session, never
	// one another session still holds: the 12 bits wrap after 4096 sessions
	for (bool used = true; used;) {
		d->m.sid = 0x49520000 + ((++fSessions & 0xfff) << 12);
		used = false;
		for (IrisStream *o = fCore->streams(); o != NULL && !used; o = o->next)
			used = o != s && sc(o) != NULL && sc(o)->m.sid == d->m.sid;
	}
	say("decoder: %s session 0x%08x, announced %ux%u", kCodecs[s->codec].name, d->m.sid, d->annW, d->annH);
	// every buffer first: a session that cannot have them is refused alone, before the firmware
	// knows of it, instead of failing every session
	d->b5 = fCore->streamNewBuf(s, kCodecs[s->codec].buf5, false);
	d->b6 = fCore->streamNewBuf(s, sizeType6(s->codec, d->annW, d->annH), false);
	d->b7 = fCore->streamNewBuf(s, kCodecs[s->codec].buf7, false);
	for (uint32_t i = 0; i < kScInputBufs; i++)
		d->input[i] = fCore->streamNewBuf(s, kCodecs[s->codec].inputBytes, true);
	bool have = d->b5 != NULL && d->b6 != NULL && d->b7 != NULL;
	for (uint32_t i = 0; i < kScInputBufs; i++)
		have = have && d->input[i] != NULL;
	if (!have)
		return fCore->streamRefuse(s, "no memory or codec addresses for the session's buffers");

	if (!sendSession(kCmdOpen, open, 2) || !fCore->waitFor(&d->m.openDone, kResponseMs, "session open"))
		return fCore->streamFail(s, "session open failed");
	s->open = true;
	if (!streamConfigure(d, false, d->annW, d->annH, kCodecs[s->codec].preCount))
		return fCore->streamFail(s, "the property block was not sent");
	if (!giveInternal(5, d->b5) || !giveInternal(6, d->b6) || !giveInternal(7, d->b7))
		return fCore->streamFail(s, "the internal buffers were not sent");
	if (!sendSession(kCmdLoad, NULL, 0) || !fCore->waitFor(&d->m.loadDone, kResponseMs, "load resources"))
		return fCore->streamFail(s, "load resources failed");
	if (!sendSession(kCmdStart, NULL, 0) || !fCore->waitFor(&d->m.startDone, kResponseMs, "start"))
		return fCore->streamFail(s, "start failed");
	return true;
}

// spec 6.3, after the event: the stream's own size and buffer count, buffers 6 and 7 taken back and
// given again, the continue command, then every stream 0 and stream 1 buffer
bool
IrisSc8280xp::streamReconfigure(ScStream *d, bool midStream)
{
	IrisStream *e = d->s;
	ScSession *s = &d->m;
	// the picture shown: the crop rectangle's width and height where the event has one, else the
	// frame size property. Spec 6.6's size rules take the coded size, the frame size property: the
	// buffers and their layout use the larger of the two, so a crop can never make them smaller than
	// what the firmware writes
	uint32_t w = s->evCropW != 0 ? s->evCropW : s->evWidth, h = s->evCropH != 0 ? s->evCropH : s->evHeight;
	uint32_t cw = s->evWidth > w ? s->evWidth : w, ch = s->evHeight > h ? s->evHeight : h;
	uint32_t count0 = s->evCount;
	bool anySize = (e->flags & kPDIrisOpenAnySize) != 0;

	say("decoder: session 0x%08x %ssequence change: second word 0x%08x, frame %ux%u, picture %ux%u, buffer count %u, 0x01003007 data 0x%x",
	    s->sid, midStream ? "mid-stream " : "", s->evSecond, s->evWidth, s->evHeight, w, h, count0, s->evDepth);
	d->evHandled = s->events;
	// spec 6.8: 10-bit streams carry 0x20002 there. nothing about 10-bit output is known
	if (s->evDepth != 0)
		return fCore->streamRefuse(e, "the stream is not 8-bit (spec 6.8)");
	// spec 6.7: H.264 and HEVC below 320x240 ended in a firmware fatal error on the test equipment
	if (e->codec != kPDIrisCodecVP9 && (w < 320 || h < 240) && !anySize)
		return fCore->streamRefuse(e, "H.264 and HEVC below 320x240 are refused (spec 6.7)");
	if (anySize && (w < 320 || h < 240))
		say("decoder: session 0x%08x: %ux%u is below 320x240 and goes on only because the client asked (kPDIrisOpenAnySize)", s->sid, w, h);
	if (w == 0 || h == 0 || !sizeAccepted(cw, ch))
		return fCore->streamRefuse(e, "the stream's picture size is outside what this driver accepts");
	if (!s->evCountValid || count0 == 0 || count0 > kScMaxStream0)
		return fCore->streamRefuse(e, "the event carries no usable buffer count");

	if (midStream) {
		// spec 6.7.2: the output side flushed twice, both acknowledged, every output buffer back empty.
		// the input side is left alone and the firmware goes on with the access units it holds
		const uint32_t flush1[1] = { kFlushFirst };
		uint32_t base = s->flushCount, s0Base = s->s0Returned;

		say("decoder: session 0x%08x: picture size changes from %ux%u to %ux%u (spec 6.7.2)", s->sid, d->w, d->h, w, h);
		if (!sendSession(kCmdFlush, flush1, 1) || !sendSession(kCmdFlush, flush1, 1) ||
		    !fCore->waitCount(&s->flushCount, base + 2, kResponseMs, "the output flushes of a size change"))
			return fCore->streamFail(e, "the output flushes of the size change were not answered");
		// nothing is unmapped while the firmware may still write to it
		for (uint32_t ms = 0; !outputsBack(d, s0Base); ms += 5) {
			if (ms >= kResponseMs || s->fatal || s->unknownEvent || s->status != 0)
				return fCore->streamFail(e, "the output buffers did not all come back after the size change's flushes");
			fCore->waitOn(kWaitNotEqual, &s->flushReturned, s->flushReturned, 5, NULL);
		}
		// the buffers of the old size: stream 0 and the stream 1 buffers back from the firmware are
		// freed now, those holding a frame not yet fetched once it is fetched
		for (uint32_t i = 0; i < d->count0; i++) {
			fCore->dropBuf(d->stream0[i]);
			d->stream0[i] = NULL;
		}
		d->count0 = 0;
		for (uint32_t i = 0; i < kScStream1Bufs; i++) {
			if (d->stream1[i] != NULL && d->s1State[i] != kS1Ready)
				fCore->dropBuf(d->stream1[i]);
			d->stream1[i] = NULL;
			d->s1State[i] = kS1Host;
		}
		d->gen++;
		d->configured = false;
	}
	d->w = w;
	d->h = h;
	d->codedW = cw;
	d->codedH = ch;
	d->stride = alignUp(cw, 128);
	d->sliceH = alignUp(ch, 32);
	uint32_t size2 = sizeType2(cw, ch), size3 = sizeType3(cw, ch), size6 = sizeType6(e->codec, cw, ch);
	IrisBuf *grown6 = NULL;

	// every new buffer before anything is sent: a session that cannot have them is refused alone
	// (streamRefuse closes its hardware session) instead of failing every session
	const char *noBufs = "no memory or codec addresses for the output buffers of the stream's size";
	if (size6 > d->b6->size && (grown6 = fCore->streamNewBuf(e, size6, false)) == NULL)
		return fCore->streamRefuse(e, noBufs);
	for (uint32_t i = 0; i < count0; i++) {
		if ((d->stream0[i] = fCore->streamNewBuf(e, size2, false)) == NULL)
			return fCore->streamRefuse(e, noBufs);
		d->count0 = i + 1;
	}
	for (uint32_t i = 0; i < kScStream1Bufs; i++) {
		if ((d->stream1[i] = fCore->streamNewBuf(e, size3, true)) == NULL)
			return fCore->streamRefuse(e, noBufs);
		d->s1State[i] = kS1Host;
	}

	if (!streamConfigure(d, true, cw, ch, count0))
		return fCore->streamFail(e, "the property block was not sent");
	uint32_t base = s->released;
	if (!takeInternal(6, d->b6) || !fCore->waitCount(&s->released, base + 1, kResponseMs, "internal buffer 6 back"))
		return fCore->streamFail(e, "internal buffer 6 did not come back");
	if (!takeInternal(7, d->b7) || !fCore->waitCount(&s->released, base + 2, kResponseMs, "internal buffer 7 back"))
		return fCore->streamFail(e, "internal buffer 7 did not come back");
	// buffer 6 follows the stream's size when the announced size was too small for it. The old one
	// came back above, so it is unmapped and freed
	if (grown6 != NULL) {
		say("decoder: internal buffer 6 grows from 0x%x to 0x%x bytes", d->b6->size, size6);
		fCore->dropBuf(d->b6);
		d->b6 = grown6;
	}
	if (!giveInternal(6, d->b6) || !giveInternal(7, d->b7))
		return fCore->streamFail(e, "the internal buffers were not sent");
	// 1 at the first change in every PureDarwin session and in the sweep, 2 at a change in mid-stream
	// (spec 6.7.2). its meaning is not established, the observed values are copied
	const uint32_t v1015[1] = { midStream ? 2u : 1u }, v1017[1] = { 4 };
	if (!setProperty1(0x00001015, v1015, 1) || !setProperty1(0x00001017, v1017, 1))
		return fCore->streamFail(e, "the properties were not sent");
	if (!sendSession(kCmdContinue, NULL, 0))
		return fCore->streamFail(e, "continue was not sent");

	for (uint32_t i = 0; i < count0; i++)
		if (!queueOutput(0, i, d->stream0[i]))
			return fCore->streamFail(e, "the stream 0 buffers were not sent");
	for (uint32_t i = 0; i < kScStream1Bufs; i++) {
		if (!queueOutput(1, i, d->stream1[i]))
			return fCore->streamFail(e, "the stream 1 buffers were not sent");
		d->s1State[i] = kS1Queued;
	}
	d->configured = true;
	return true;
}

// called from handle() for every output message of a session. (Spec 5.5) words are counted after
// the session id there, so word n is w[2 + n]. A picture goes to the core's ready queue: NV12, luma
// from offset 0 and CbCr from stride x the rounded-up height, both with the stride of the type 3
// frame size (spec 5.5 and 6.6, confirmed bit-exact on hardware, spec 14.8 and 14.18)
void
IrisSc8280xp::streamOutput(ScStream *d, const uint32_t *w, uint32_t words)
{
	if (words < 26)
		return;
	uint32_t stream = w[3], stamp = w[7], flags = w[8], filled = w[13], width = w[15], height = w[16], iova = w[23];
	uint32_t slot = kScStream1Bufs;

	for (uint32_t i = 0; stream == 1 && i < kScStream1Bufs; i++)
		if (d->stream1[i] != NULL && d->stream1[i]->iova == iova)
			slot = i;
	// the flush form (size 104), or a picture-form message with nothing in it: the buffer is back
	if (words < 28 || (filled == 0 && (flags & 1) == 0)) {
		d->m.flushReturned++;
		if (stream == 0)
			d->m.s0Returned++;
		if (slot < kScStream1Bufs && d->s1State[slot] == kS1Queued)
			d->s1State[slot] = kS1Host;
		return;
	}
	if (filled == 0) {
		d->eosSeen = true;              // word 6 is 1 and the filled size is 0 (spec 5.4)
		if (stream == 0)
			d->m.s0Returned++;
		if (slot < kScStream1Bufs && d->s1State[slot] == kS1Queued)
			d->s1State[slot] = kS1Host;
		return;
	}
	if ((flags & 1) != 0)
		d->eosSeen = true;
	// a refused session is being run to its end (spec 14.21): its pictures are not kept, their
	// buffers go back to the firmware from streamRefuseDrain
	if (d->m.refused != NULL) {
		if (slot < kScStream1Bufs && d->s1State[slot] == kS1Queued)
			d->s1State[slot] = kS1Host;
		return;
	}
	// only a buffer the firmware holds comes back with a picture. A second return of one is not
	// queued twice
	if (slot == kScStream1Bufs || d->s1State[slot] != kS1Queued) {
		say("decoder: output on stream %u at 0x%08x is not a stream 1 buffer the firmware holds", stream, iova);
		d->m.refused = "a picture in a buffer the firmware does not hold";
		return;
	}
	// the firmware reports the display size (spec 5.5 words 13 and 14), which is the session's, or
	// for VP9 the frame size of the sequence change (spec 14.19, 648x368 for 641x361). The picture
	// is the session's top left w x h either way. A size outside the frame is not used
	if (width == 0 || height == 0 || width > d->codedW || height > d->codedH) {
		say("decoder: a %ux%u picture in a session of %ux%u (frame %ux%u)", width, height, d->w, d->h, d->codedW, d->codedH);
		d->s1State[slot] = kS1Host;
		d->m.refused = "a picture larger than the session's frame";
		return;
	}
	if (width > d->w)
		width = d->w;
	if (height > d->h)
		height = d->h;
	IrisFrame f;
	bzero(&f, sizeof(f));
	f.b = d->stream1[slot];
	f.tag = stamp;
	f.width = width;
	f.height = height;
	f.yOffset = 0;
	f.uvOffset = d->stride * d->sliceH;
	f.stride = d->stride;
	f.filled = filled;
	f.slot = slot;
	f.gen = d->gen;
	if (!fCore->frameReady(d->s, &f)) {
		say("decoder: no room in the ready queue for the picture at 0x%08x", iova);
		d->s1State[slot] = kS1Host;
		d->m.refused = "no room in the ready queue for a picture";
		return;
	}
	d->s1State[slot] = kS1Ready;
}

// queue 1 drained once (which serves every session), and what it brought this one looked at
bool
IrisSc8280xp::streamPoll(ScStream *d)
{
	fCore->lockQueues();
	drain();
	fCore->unlockQueues();
	if (d->m.fatal)
		return fCore->streamFail(d->s, "the firmware sent its failure event (spec 6.7)");
	if (d->m.unknownEvent)
		return fCore->streamFail(d->s, "a packet the spec does not describe");
	if (d->m.status != 0)
		return fCore->streamFail(d->s, "a message carried a nonzero status");
	// a picture this driver will not take, on a firmware that is answering: the session is ended as
	// an ordinary one is, which also stops the decoder through the firmware. Restarting the firmware
	// while the decoder works on a frame leaves it unable to decode (spec 14.20)
	if (d->m.refused != NULL)
		return fCore->streamRefuse(d->s, d->m.refused);
	// spec 6.7.2: another sequence change once the stream runs is a new picture size in mid-stream
	if (d->configured && d->m.events > d->evHandled)
		return streamReconfigure(d, true);
	return true;
}

// the above, and with configure the first sequence change answered if it has come (spec 6.3)
bool
IrisSc8280xp::streamPump(IrisStream *s, bool configure)
{
	ScStream *d = sc(s);

	if (!streamPoll(d))
		return false;
	if (configure && d->m.seqChange && !d->configured && !streamReconfigure(d))
		return false;
	return true;
}

// one access unit into a free input buffer. The timestamp the firmware carries is 32 bits (spec 5.4
// word 2, the low word of the test equipment's nanoseconds). it is the input's tag, the low half of
// the client's pts, and the core keeps the whole pts beside it
IOReturn
IrisSc8280xp::streamInput(IrisStream *e, IOMemoryDescriptor *desc, const void *data, uint32_t len, int64_t pts)
{
	ScStream *d = sc(e);
	const uint32_t all = (1u << kScInputBufs) - 1;
	uint32_t slot = kScInputBufs;
	ScSession *s = &d->m;

	if (!streamPoll(d))
		return kIOReturnIOError;
	if (s->seqChange && !d->configured && !streamReconfigure(d))
		return kIOReturnIOError;
	// every input buffer with the firmware: wait for one, in short slices so that a sequence change
	// in mid-stream, which holds the firmware until the host answers it (spec 6.7.2), is answered
	for (uint32_t ms = 0; s->inputBusy == all; ms += 5) {
		if (ms >= kResponseMs) {
			// every stream 1 buffer may be waiting for the client: it must fetch frames first
			if (e->readyCount > 0)
				return kIOReturnNoSpace;
			fCore->streamFail(e, "no input buffer came back in 2 s");
			return kIOReturnIOError;
		}
		fCore->waitOn(kWaitNotEqual, &s->inputBusy, all, 5, NULL);
		if (!streamPoll(d))
			return kIOReturnIOError;
	}
	if (s->seqChange && !d->configured && !streamReconfigure(d))
		return kIOReturnIOError;
	for (uint32_t i = 0; i < kScInputBufs && slot == kScInputBufs; i++)
		if ((s->inputBusy & (1u << i)) == 0)
			slot = i;
	if (slot == kScInputBufs)
		return kIOReturnNoSpace;

	IrisBuf *b = d->input[slot];
	if (desc != NULL) {
		if (desc->readBytes(0, (void *)b->va, len) != len) {
			say("decoder: could not read the client's access unit");
			return kIOReturnVMError;
		}
	} else {
		memcpy((void *)b->va, data, len);
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	fCore->rememberPts(e, (uint32_t)pts, pts);
	const uint32_t w[12] = { 0, (uint32_t)pts, 0, 0, 0, 0, b->size, len, slot, b->iova, 0, 0 };
	s->inputBusy |= 1u << slot;
	if (!sendSession(kCmdInput, w, 12)) {
		fCore->streamFail(e, "the input buffer was not sent");
		return kIOReturnIOError;
	}
	e->ausIn++;

	// spec 6.3: before it decodes anything the firmware answers the first access unit that carries
	// the parameter sets with the sequence change. Wait for that, or for this buffer to come back
	if (!d->configured) {
		for (uint32_t ms = 0; ms < kDecodeMs && !s->seqChange && (s->inputBusy & (1u << slot)) != 0; ms += 5) {
			fCore->waitOn(kWaitFlag, &s->seqChange, 0, 5, NULL);
			if (s->fatal || s->unknownEvent || s->status != 0)
				break;
		}
		if (!streamPoll(d))
			return kIOReturnIOError;
		if (s->seqChange && !streamReconfigure(d))
			return kIOReturnIOError;
	}
	return kIOReturnSuccess;
}

// a picture the core took off its ready queue. Fetched: a buffer of an earlier size is done with.
// until the end-of-stream marker has come back the firmware needs a buffer of the current size again
// (spec 6.4). Let go unseen at close: a buffer of the current size goes back to the firmware, one of
// an earlier size waits for the session's buffers to be freed
bool
IrisSc8280xp::frameDone(IrisStream *s, IrisFrame *f, bool discard)
{
	ScStream *d = sc(s);
	bool current = f->gen == d->gen;

	if (discard) {
		if (!current)
			return true;
		if (!queueOutput(1, f->slot, d->stream1[f->slot]))
			return fCore->streamFail(s, "an output buffer was not sent back");
		d->s1State[f->slot] = kS1Queued;
		return true;
	}
	if (!current) {
		fCore->dropBuf(f->b);
	} else if (!d->eosSeen) {
		if (!queueOutput(1, f->slot, f->b)) {
			fCore->streamFail(s, "an output buffer was not sent back");
			return false;
		}
		d->s1State[f->slot] = kS1Queued;
	} else {
		d->s1State[f->slot] = kS1Host;
	}
	return true;
}

// spec 5.4, 6.5: the end-of-stream marker, then the last frames and the marker's echo. Success once
// the echo is in. kIOReturnTimeout while it is not, after at most waitMs: the caller fetches frames
// (the last ones may need buffers it still holds) and calls again
IOReturn
IrisSc8280xp::streamDrain(IrisStream *e, uint32_t waitMs)
{
	ScStream *d = sc(e);

	if (e->failed)
		return kIOReturnIOError;
	if (!e->open || e->ended)
		return kIOReturnSuccess;
	if (!streamPoll(d))
		return kIOReturnIOError;
	if (d->m.seqChange && !d->configured && !streamReconfigure(d))
		return kIOReturnIOError;
	if (!d->configured) {
		// the firmware never announced a stream, so there is nothing to wait for
		e->ended = true;
		return kIOReturnSuccess;
	}
	if (!d->eosSent) {
		const uint32_t w[12] = { 0, 0, 1, 0, 0, 0, 0, 0, 0, kEosIova, 0, 0 };

		if (!sendSession(kCmdInput, w, 12)) {
			fCore->streamFail(e, "the end-of-stream marker was not sent");
			return kIOReturnIOError;
		}
		d->eosSent = true;
		clock_get_uptime(&d->eosAt);
	}
	fCore->waitOn(kWaitFlag, &d->eosSeen, 0, waitMs, NULL);
	if (!streamPoll(d))
		return kIOReturnIOError;
	if (!d->eosSeen) {
		uint64_t now, ns;

		clock_get_uptime(&now);
		absolutetime_to_nanoseconds(now - d->eosAt, &ns);
		// with nothing held back by the client, five seconds without the echo is a failure
		if (e->readyCount == 0 && ns > (uint64_t)kDecodeMs * 1000000) {
			fCore->streamFail(e, "the end of stream never came back");
			return kIOReturnIOError;
		}
		return kIOReturnTimeout;
	}
	e->ended = true;
	return kIOReturnSuccess;
}

// spec 14.21: a flush while the decoder still works on input made the firmware fail, so a refused
// session is first run to its end as in 6.5: the end-of-stream marker, every picture thrown away and
// its buffer given back, until the marker's echo. False after streamFail
bool
IrisSc8280xp::streamRefuseDrain(IrisStream *e)
{
	ScStream *d = sc(e);
	ScSession *s = &d->m;

	if (!d->eosSent) {
		const uint32_t w[12] = { 0, 0, 1, 0, 0, 0, 0, 0, 0, kEosIova, 0, 0 };

		if (!sendSession(kCmdInput, w, 12))
			return fCore->streamFail(e, "the end-of-stream marker was not sent");
		d->eosSent = true;
	}
	for (uint32_t ms = 0; ms < kDecodeMs && !d->eosSeen; ms += 5) {
		// the pictures the client never fetched, then every buffer the host holds
		while (e->readyCount > 0) {
			IrisFrame f = e->ready[e->readyHead];

			e->readyHead = (e->readyHead + 1) % kIrisReady;
			e->readyCount--;
			if (f.gen == d->gen && d->s1State[f.slot] == kS1Ready)
				d->s1State[f.slot] = kS1Host;
		}
		for (uint32_t i = 0; i < kScStream1Bufs; i++) {
			if (d->stream1[i] == NULL || d->s1State[i] != kS1Host)
				continue;
			if (!queueOutput(1, i, d->stream1[i]))
				return fCore->streamFail(e, "an output buffer was not sent back");
			d->s1State[i] = kS1Queued;
		}
		fCore->waitOn(kWaitFlag, &d->eosSeen, 0, 5, NULL);
		if (s->fatal || s->unknownEvent || s->status != 0)
			break;
	}
	if (s->fatal)
		return fCore->streamFail(e, "the firmware sent its failure event (spec 6.7)");
	if (s->unknownEvent)
		return fCore->streamFail(e, "a packet the spec does not describe");
	if (s->status != 0)
		return fCore->streamFail(e, "a message carried a nonzero status");
	if (!d->eosSeen)
		return fCore->streamFail(e, "the end of stream never came back");
	say("decoder: session 0x%08x ran to its end, its pictures thrown away", s->sid);
	return true;
}

// spec 6.5 after the marker: the two flushes, stop, release, close, then the session's memory
bool
IrisSc8280xp::streamFinish(IrisStream *e)
{
	const uint32_t flush1[1] = { kFlushFirst }, flush2[1] = { kFlushSecond };
	ScStream *d = sc(e);
	ScSession *s = &d->m;

	if (!e->open)
		return true;
	if (s->refused != NULL && d->configured && !d->eosSeen && !streamRefuseDrain(e))
		return false;
	if (d->configured) {
		s->flushDone = false;
		if (!sendSession(kCmdFlush, flush1, 1) || !fCore->waitFor(&s->flushDone, kResponseMs, "first flush"))
			return fCore->streamFail(e, "the first flush was not answered");
		// as the capture did: the stream 1 buffers the host holds (the first flush returned those
		// the firmware had) queued again for the second flush to return. at most eight, as the
		// first PureDarwin sessions did (spec 14.8)
		for (uint32_t i = 0, n = 0; i < kScStream1Bufs && n < 8; i++) {
			if (d->stream1[i] == NULL || d->s1State[i] != kS1Host)
				continue;
			if (!queueOutput(1, i, d->stream1[i]))
				return fCore->streamFail(e, "an output buffer was not sent");
			d->s1State[i] = kS1Queued;
			n++;
		}
		s->flushDone = false;
		if (!sendSession(kCmdFlush, flush2, 1) || !fCore->waitFor(&s->flushDone, kResponseMs, "second flush"))
			return fCore->streamFail(e, "the second flush was not answered");
	}
	// without a sequence change no output buffer was ever queued. the capture has no such session,
	// so stop, release and close alone are this driver's choice there
	if (!sendSession(kCmdStop, NULL, 0) || !fCore->waitFor(&s->stopDone, kResponseMs, "stop"))
		return fCore->streamFail(e, "stop was not answered");
	if (!sendSession(kCmdRelease, NULL, 0) || !fCore->waitFor(&s->releaseDone, kResponseMs, "release resources"))
		return fCore->streamFail(e, "release resources was not answered");
	if (!sendSession(kCmdClose, NULL, 0) || !fCore->waitFor(&s->closeDone, kResponseMs, "session close"))
		return fCore->streamFail(e, "session close was not answered");
	say("decoder: session 0x%08x closed: %u access units in, %u frames out", s->sid, e->ausIn, e->framesOut);
	e->open = false;
	d->configured = d->eosSent = d->eosSeen = false;
	e->ended = false;
	s->sid = 0;
	fCore->streamFreeBufs(e);
	return true;
}
