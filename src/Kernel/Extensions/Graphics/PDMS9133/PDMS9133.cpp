// PDMS9133.cpp - MacroSilicon MS9133 USB 3.0 to HDMI adapter (345f:9133) as a display
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Protocol as observed on the device. Starting point: the behavioural notes in ms9133d's
// docs/PROTOCOL.md (github.com/EmilPopovic/ms9133d, commit 8b711a3), re-checked against the
// adapter with our own descriptor dumps and register reads before any of this was written:
//  - registers go through 8 byte HID feature reports, wValue 0x0300, wIndex 0. A read sets
//    [b5 hi lo 0..] and gets the value back in byte 3, a write sets [a6 reg d0..d5]
//  - frames go out on bulk OUT 0x04 of interface 3 as UYVY with an 8 byte header
//    (ff 00, x/16, y be16, w/16, h be16) and an 8 byte terminator (ff c0 0..)
//  - the engine (reg 05) is enabled only after the first frame is in. 32 reads 1 with a sink
//    attached, c000-c0ff is the sink's EDID
//  - it blanks without a steady feed, so idle frames are resent
// What our own probing added or corrected:
//  - fb07 reads 2 only for an instant after 05 <= 1 and 0 from then on, healthy or not, so it
//    says the engine took the mode, not that the stream is alive
//  - a frame cut short leaves the device's frame fifo out of step and every later frame is
//    thrown away or jams. CLEAR_FEATURE(HALT) on the bulk endpoint resets that fifo: with it in
//    every modeset the stream comes up in well under a second, without it rarely at all
//  - this firmware (bcdDevice 31.00) ignores the rectangle in the header: a partial frame's
//    pixels land from the top left on, whatever x, y, w and h say. Only whole frames are sent
//  - measured through an HDMI capture card: BT.601 studio range in gives full range RGB out,
//    grey 32/64/128/192 back as 31/64/128/192 and the primaries within two codes. BT.709 or
//    full range in comes back wrong
//  - pixel format 0x1100 in register 01 is not packed RGB, 0x2200 (UYVY) is the one used
//  - reading c424, one of the registers another host reads at plug, reset the device here; it
//    is left alone. 07 is never written 0

#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOSubMemoryDescriptor.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/graphics/IOFramebuffer.h>
#include <IOKit/usb/IOUSBInterface.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/IOUSBPipe.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>

#define kDepth		0
#define kBuffers	3		// 0 and 1 the presenter's flip pair, 2 the aperture
#define kAperture	2
#define kHz		60
#define kChunk		65536		// the xhci port's largest bulk transfer
#define kInFlight	32
#define kHdr		8

// the mode numbers register 02 takes; 0x8100 seen in use, the rest the same family's table
static const struct { uint16_t width, height, code; } sModes[] = {
	{ 640, 480, 0x4000 }, { 800, 600, 0x4200 }, { 1024, 768, 0x4700 }, { 1152, 864, 0x4c00 },
	{ 1280, 720, 0x4f00 }, { 1280, 768, 0x5400 }, { 1280, 800, 0x5700 }, { 1280, 960, 0x5b00 },
	{ 1280, 1024, 0x6000 }, { 1360, 768, 0x6400 }, { 1366, 768, 0x6600 }, { 1400, 1050, 0x6700 },
	{ 1440, 900, 0x6b00 }, { 1600, 1200, 0x7300 }, { 1680, 1050, 0x7800 }, { 1920, 1080, 0x8100 },
};
#define kModeCount	(sizeof(sModes) / sizeof(sModes[0]))
#define kMaxW		1920
#define kMaxH		1200
#define kDefaultMode	16		// 1920x1080

class PDMS9133 : public IOFramebuffer
{
	OSDeclareDefaultStructors(PDMS9133);

	IOUSBInterface *fInterface;
	IOUSBDevice *fDevice;
	IOUSBPipe *fOut;

	IOBufferMemoryDescriptor *fBuffer[kBuffers];
	IOBufferMemoryDescriptor *fFull;	// header, the whole screen in uyvy, terminator
	uint32_t *fShown;			// the xrgb fFull was made from

	IOLock *fLock;
	uint64_t fSeq;
	int fFront;
	IODisplayModeID fMode;
	bool fModeChanged;
	uint64_t fPeriod, fNextVblank;
	IOFBInterruptProc fConnectProc;
	OSObject *fConnectTarget;
	void *fConnectRef;

	// the worker
	volatile bool fStop, fDone;
	bool fSink;
	bool fTest;			// pdms9133test=1: a colour and grey pattern in place of the desktop
	IODisplayModeID fShownMode;
	uint32_t fStalls, fRelocks;
	uint32_t fFrames;		// sent since the last lock
	uint32_t fFailOff;		// where the last failed frame stopped
	IOReturn fFailStatus;

	// transfers in flight
	IOLock *fXferLock;
	int fPending;
	IOReturn fXferError;

	IOReturn setReport(const uint8_t b[8]);
	int readReg(uint16_t addr);
	IOReturn writeReg(uint8_t reg, const uint8_t *d, int n);
	void readEDID(void);
	bool lockDance(void);
	void teardown(void);
	IOReturn send(IOBufferMemoryDescriptor *md, uint32_t len, uint32_t ms);
	void pattern(void);
	void recover(const char *what);
	void convert(const uint32_t *src, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
	bool damage(const uint32_t *src, uint32_t *x1, uint32_t *y1, uint32_t *x2, uint32_t *y2);
	void connectChanged(void);
	static void xferDone(void *target, void *param, IOReturn status, UInt32 remaining);
	static void workerEntry(void *arg, wait_result_t);
	void worker(void);

public:
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	void free(void) override;
	IOReturn registerForInterruptType(IOSelect interruptType, IOFBInterruptProc proc,
		OSObject *target, void *ref, void **interruptRef) override;
	IOReturn unregisterInterrupt(void *interruptRef) override;
	IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
		IOUserClient **handler) override;

	IOReturn enableController() override;
	const char *getPixelFormats() override;
	IOReturn getCurrentDisplayMode(IODisplayModeID *displayMode, IOIndex *depth) override;
	IOReturn setDisplayMode(IODisplayModeID displayMode, IOIndex depth) override;
	IODeviceMemory *getApertureRange(IOPixelAperture aperture) override;
	IODeviceMemory *getVRAMRange(void) override;
	IOReturn getInformationForDisplayMode(IODisplayModeID displayMode,
		IODisplayModeInformation *info) override;
	UInt64 getPixelFormatsForDisplayMode(IODisplayModeID displayMode, IOIndex depth) override;
	IOReturn getPixelInformation(IODisplayModeID displayMode, IOIndex depth,
		IOPixelAperture aperture, IOPixelInformation *info) override;
	IOReturn getDisplayModes(IODisplayModeID *allDisplayModes) override;
	IOItemCount getDisplayModeCount(void) override;

	uint32_t width(void) { return sModes[fMode - 1].width; }
	uint32_t height(void) { return sModes[fMode - 1].height; }
	IOBufferMemoryDescriptor *buffer(UInt32 i) { return i < 2 ? fBuffer[i] : NULL; }
	void flip(int buffer, uint64_t *seq, uint64_t *ns);
	void presenterGone(void);
};

OSDefineMetaClassAndStructors(PDMS9133, IOFramebuffer);

// ---- registers

IOReturn
PDMS9133::setReport(const uint8_t b[8])
{
	uint8_t buf[8];
	IOUSBDevRequest r;

	bcopy(b, buf, 8);
	r.bmRequestType = 0x21;		// class, interface, out
	r.bRequest = 0x09;		// SET_REPORT
	r.wValue = 0x0300;		// feature report 0
	r.wIndex = 0;
	r.wLength = 8;
	r.pData = buf;
	r.wLenDone = 0;
	return fDevice->DeviceRequest(&r);
}

int
PDMS9133::readReg(uint16_t addr)
{
	uint8_t q[8] = { 0xb5, (uint8_t)(addr >> 8), (uint8_t)addr, 0, 0, 0, 0, 0 };
	uint8_t a[8] = { 0 };
	IOUSBDevRequest r;

	if (setReport(q) != kIOReturnSuccess)
		return -1;
	r.bmRequestType = 0xa1;
	r.bRequest = 0x01;		// GET_REPORT
	r.wValue = 0x0300;
	r.wIndex = 0;
	r.wLength = 8;
	r.pData = a;
	r.wLenDone = 0;
	if (fDevice->DeviceRequest(&r) != kIOReturnSuccess)
		return -1;
	return a[3];
}

IOReturn
PDMS9133::writeReg(uint8_t reg, const uint8_t *d, int n)
{
	uint8_t q[8] = { 0xa6, reg, 0, 0, 0, 0, 0, 0 };

	for (int i = 0; i < n && i < 6; i++)
		q[2 + i] = d[i];
	return setReport(q);
}

#define W1(reg, a)	do { uint8_t _d[1] = { a }; writeReg(reg, _d, 1); } while (0)

void
PDMS9133::readEDID(void)
{
	uint8_t edid[256];
	int n = 128;

	for (int i = 0; i < n; i++) {
		int v = readReg(0xc000 + i);
		if (v < 0)
			return;
		edid[i] = (uint8_t)v;
		if (i == 126 && v > 0)
			n = 256;
	}
	setProperty("IODisplayEDID", edid, n);
	// the first detailed timing is the sink's preferred mode
	uint32_t w = edid[56] | (edid[58] & 0xf0) << 4, h = edid[59] | (edid[61] & 0xf0) << 4;
	IOLog("PDMS9133: sink prefers %ux%u\n", w, h);
	for (IODisplayModeID i = 0; i < (IODisplayModeID)kModeCount; i++) {
		if (sModes[i].width == w && sModes[i].height == h) {
			IOLockLock(fLock);
			if (fMode != i + 1) {
				fMode = i + 1;
				fModeChanged = true;
			}
			IOLockUnlock(fLock);
		}
	}
}

// ---- frames

// BT.601, studio range. b g r x in memory
static inline void
pixel(uint32_t p, int *r, int *g, int *b)
{
	*b = p & 0xff;
	*g = (p >> 8) & 0xff;
	*r = (p >> 16) & 0xff;
}

static inline uint8_t
luma(int r, int g, int b)
{
	return (uint8_t)(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
}

// x and w even; rows of src are the mode's width, fFull's body rows the same in uyvy
void
PDMS9133::convert(const uint32_t *src, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	uint32_t pitch = width();
	uint8_t *body = (uint8_t *)fFull->getBytesNoCopy() + kHdr;

	for (uint32_t j = y; j < y + h; j++) {
		const uint32_t *s = src + (size_t)j * pitch + x;
		uint8_t *d = body + ((size_t)j * pitch + x) * 2;
		for (uint32_t i = 0; i < w; i += 2, s += 2, d += 4) {
			int r0, g0, b0, r1, g1, b1;
			pixel(s[0], &r0, &g0, &b0);
			pixel(s[1], &r1, &g1, &b1);
			int r = (r0 + r1 + 1) >> 1, g = (g0 + g1 + 1) >> 1, b = (b0 + b1 + 1) >> 1;
			// offset so the shifts stay on non-negative values
			d[0] = (uint8_t)((-38 * r - 74 * g + 112 * b + 32896) >> 8);
			d[1] = luma(r0, g0, b0);
			d[2] = (uint8_t)((112 * r - 94 * g - 18 * b + 32896) >> 8);
			d[3] = luma(r1, g1, b1);
		}
		bcopy(src + (size_t)j * pitch + x, fShown + (size_t)j * pitch + x, w * 4);
	}
}

// the bounds of what differs from what was last sent, x to 16 pixels as the header counts them
bool
PDMS9133::damage(const uint32_t *src, uint32_t *x1, uint32_t *y1, uint32_t *x2, uint32_t *y2)
{
	uint32_t w = width(), h = height();
	uint32_t lx = w, hx = 0, ly = h, hy = 0;

	for (uint32_t j = 0; j < h; j++) {
		const uint32_t *a = src + (size_t)j * w, *b = fShown + (size_t)j * w;
		if (memcmp(a, b, w * 4) == 0)
			continue;
		uint32_t l = 0, r = w;
		while (a[l] == b[l])
			l++;
		while (a[r - 1] == b[r - 1])
			r--;
		lx = l < lx ? l : lx;
		hx = r > hx ? r : hx;
		ly = j < ly ? j : ly;
		hy = j + 1;
	}
	if (hy == 0)
		return false;
	*x1 = lx & ~15U;
	*x2 = (hx + 15) & ~15U;
	if (*x2 > w)
		*x2 = w;
	*y1 = ly;
	*y2 = hy;
	return true;
}

static void
header(uint8_t *p, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	p[0] = 0xff;
	p[1] = 0x00;
	p[2] = (uint8_t)(x / 16);
	p[3] = (uint8_t)(y >> 8);
	p[4] = (uint8_t)y;
	p[5] = (uint8_t)(w / 16);
	p[6] = (uint8_t)(h >> 8);
	p[7] = (uint8_t)h;
}

static void
terminator(uint8_t *p)
{
	static const uint8_t t[8] = { 0xff, 0xc0, 0, 0, 0, 0, 0, 0 };
	bcopy(t, p, 8);
}

void
PDMS9133::xferDone(void *target, void *param, IOReturn status, UInt32 remaining)
{
	PDMS9133 *me = (PDMS9133 *)target;

	((IOMemoryDescriptor *)param)->release();
	IOLockLock(me->fXferLock);
	if (status != kIOReturnSuccess && me->fXferError == kIOReturnSuccess)
		me->fXferError = status;
	me->fPending--;
	IOLockWakeup(me->fXferLock, &me->fPending, false);
	IOLockUnlock(me->fXferLock);
}

// in 64 KiB pieces, kInFlight queued; a fifo that stops taking data times out the whole frame
IOReturn
PDMS9133::send(IOBufferMemoryDescriptor *md, uint32_t len, uint32_t ms)
{
	uint64_t deadline;
	IOReturn err = kIOReturnSuccess;

	clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
	IOLockLock(fXferLock);
	fXferError = kIOReturnSuccess;
	IOLockUnlock(fXferLock);
	for (uint32_t off = 0; off < len && err == kIOReturnSuccess; off += kChunk) {
		uint32_t n = len - off < kChunk ? len - off : kChunk;
		IOLockLock(fXferLock);
		while (fPending >= kInFlight && fXferError == kIOReturnSuccess)
			if (IOLockSleepDeadline(fXferLock, &fPending, deadline, THREAD_UNINT) != THREAD_AWAKENED)
				break;
		err = fPending >= kInFlight ? kIOReturnTimeout : fXferError;
		IOLockUnlock(fXferLock);
		if (err != kIOReturnSuccess)
			break;
		IOSubMemoryDescriptor *sub = IOSubMemoryDescriptor::withSubRange(md, off, n, kIODirectionOut);
		if (sub == NULL) {
			err = kIOReturnNoMemory;
			break;
		}
		IOUSBCompletion c = { this, &PDMS9133::xferDone, sub };
		IOLockLock(fXferLock);
		fPending++;
		IOLockUnlock(fXferLock);
		err = fOut->Write(sub, 0, 0, n, &c);
		if (err != kIOReturnSuccess) {
			sub->release();
			IOLockLock(fXferLock);
			fPending--;
			IOLockUnlock(fXferLock);
		}
	}
	IOLockLock(fXferLock);
	while (fPending > 0)
		if (IOLockSleepDeadline(fXferLock, &fPending, deadline, THREAD_UNINT) != THREAD_AWAKENED)
			break;
	if (err == kIOReturnSuccess)
		err = fPending > 0 ? kIOReturnTimeout : fXferError;
	if (err != kIOReturnSuccess) {
		fFailStatus = err;
		fFailOff = (uint32_t)(len - (uint32_t)fPending * kChunk);
	}
	IOLockUnlock(fXferLock);
	return err;
}

// a jammed fifo: drop what is queued, clear the endpoint, and lock again from the top
void
PDMS9133::recover(const char *what)
{
	uint64_t deadline;

	fStalls++;
	if (fStalls <= 20 || fStalls % 50 == 0)
		IOLog("PDMS9133: %s stalled (0x%x) near byte %u, %u frames since the lock, %u stalls\n", what,
		    fFailStatus, fFailOff, fFrames, fStalls);
	fOut->Abort();
	clock_interval_to_deadline(500, kMillisecondScale, &deadline);
	IOLockLock(fXferLock);
	while (fPending > 0)
		if (IOLockSleepDeadline(fXferLock, &fPending, deadline, THREAD_UNINT) != THREAD_AWAKENED)
			break;
	IOLockUnlock(fXferLock);
	fOut->ClearPipeStall(true);
}

// white, black, the primaries and secondaries, four greys, and a grey ramp along the bottom:
// what a capture of the output is measured against
void
PDMS9133::pattern(void)
{
	static const uint32_t patch[12] = { 0xffffff, 0x000000, 0xff0000, 0x00ff00, 0x0000ff, 0x00ffff,
	    0xff00ff, 0xffff00, 0x202020, 0x404040, 0x808080, 0xc0c0c0 };
	uint32_t w = width(), h = height(), cw = w / 12;
	uint32_t *p = (uint32_t *)fBuffer[kAperture]->getBytesNoCopy();

	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			uint32_t g = x * 255 / (w - 1);
			p[(size_t)y * w + x] = y >= h * 4 / 5 ? g << 16 | g << 8 | g : patch[x / cw < 12 ? x / cw : 11];
		}
	}
}

// the mode, then a whole frame, then the engine. fb07 reads 2 once if the engine took it, and
// a real lock goes on taking frames
bool
PDMS9133::lockDance(void)
{
	IOLockLock(fLock);
	fModeChanged = false;
	IODisplayModeID mode = fMode;
	IOLockUnlock(fLock);
	uint16_t w = sModes[mode - 1].width, h = sModes[mode - 1].height, code = sModes[mode - 1].code;
	uint8_t pw[2] = { 0x01, 0x02 };
	uint8_t res[6] = { (uint8_t)(w >> 8), (uint8_t)w, (uint8_t)(h >> 8), (uint8_t)h, 0x22, 0x00 };
	uint8_t sel[6] = { (uint8_t)(code >> 8), (uint8_t)code, (uint8_t)(w >> 8), (uint8_t)w,
	    (uint8_t)(h >> 8), (uint8_t)h };
	uint32_t len = kHdr + (uint32_t)w * h * 2 + 8;

	// all of the current front buffer, so the first frame is the real one
	uint8_t *f = (uint8_t *)fFull->getBytesNoCopy();
	header(f, 0, 0, w, h);
	terminator(f + len - 8);
	fShownMode = mode;
	if (fTest)
		pattern();
	IOLockLock(fLock);
	const uint32_t *src = (const uint32_t *)fBuffer[fTest ? kAperture : fFront]->getBytesNoCopy();
	IOLockUnlock(fLock);
	convert(src, 0, 0, w, h);

	for (int attempt = 0; attempt < 40 && !fStop; attempt++) {
		writeReg(0x07, pw, 2);
		W1(0x05, 0);
		W1(0x04, 0);
		// the device's frame fifo starts clean
		fOut->ClearPipeStall(true);
		writeReg(0x01, res, 6);
		writeReg(0x02, sel, 6);
		W1(0x04, 1);
		if (send(fFull, len, 1000) != kIOReturnSuccess) {
			recover("modeset frame");
			continue;
		}
		W1(0x05, 1);
		int lock = readReg(0xfb07), sink = 0;
		for (int i = 0; i < 3; i++)
			sink = readReg(0x32);
		if (sink != 1)
			return false;
		if (lock != 2)
			continue;
		// two more have to go through before it counts
		if (send(fFull, len, 300) != kIOReturnSuccess || send(fFull, len, 300) != kIOReturnSuccess) {
			recover("first frame");
			continue;
		}
		fFrames = 0;
		IOLog("PDMS9133: %ux%u up after %d tries\n", w, h, attempt + 1);
		return true;
	}
	return false;
}

void
PDMS9133::teardown(void)
{
	W1(0x05, 0);
	W1(0x04, 0);
}

void
PDMS9133::connectChanged(void)
{
	if (fConnectProc != NULL)
		fConnectProc(fConnectTarget, fConnectRef);
}

void
PDMS9133::workerEntry(void *arg, wait_result_t)
{
	((PDMS9133 *)arg)->worker();
	thread_terminate(current_thread());
}

void
PDMS9133::worker(void)
{
	uint64_t next = mach_absolute_time(), lastSeq = ~0ULL;
	uint32_t tick = 0;
	bool locked = false;

	while (!fStop) {
		if (!fSink) {
			// hotplug: nothing to show until a sink answers
			if (readReg(0x32) == 1) {
				fSink = true;
				readEDID();
				locked = false;
				IOLog("PDMS9133: sink attached\n");
				connectChanged();
			} else {
				IOSleep(500);
			}
			continue;
		}
		if (!locked || fModeChanged) {
			locked = lockDance();
			if (!locked) {
				fRelocks++;
				IOSleep(250);
				if (readReg(0x32) != 1) {
					fSink = false;
					connectChanged();
				}
				continue;
			}
			lastSeq = ~0ULL;
			next = mach_absolute_time();
		}

		IOLockLock(fLock);
		uint64_t seq = fSeq;
		int front = fFront;
		IOLockUnlock(fLock);
		if (fTest)
			front = kAperture;
		const uint32_t *src = (const uint32_t *)fBuffer[front]->getBytesNoCopy();
		uint32_t x1, y1, x2, y2, w = width(), h = height();
		IOReturn r = kIOReturnSuccess;

		// a flipped buffer only changes with a flip, the aperture any time. Only what changed is
		// converted, but the whole frame goes out: the device takes no rectangles. Idle, the
		// frame is sent again at half rate, as it blanks without a feed
		bool changed = (front == kAperture || seq != lastSeq) && damage(src, &x1, &y1, &x2, &y2);
		if (changed)
			convert(src, x1, y1, x2 - x1, y2 - y1);
		if (changed || (tick & 1) == 0)
			r = send(fFull, kHdr + w * h * 2 + 8, 1000);
		lastSeq = seq;
		if (r != kIOReturnSuccess) {
			recover("frame");
			locked = false;
			continue;
		}
		fFrames++;
		if (++tick % 18 == 0 && readReg(0x32) != 1) {
			IOLog("PDMS9133: sink gone\n");
			teardown();
			fSink = false;
			locked = false;
			connectChanged();
			continue;
		}
		next += fPeriod;
		uint64_t now = mach_absolute_time();
		if (next < now)
			next = now;
		else {
			assert_wait_deadline((event_t)&fDone, THREAD_UNINT, next);
			thread_block(THREAD_CONTINUE_NULL);
		}
	}
	if (fSink)
		teardown();
	IOLockLock(fLock);
	fDone = true;
	IOLockWakeup(fLock, (event_t)&fStop, false);
	IOLockUnlock(fLock);
}

// ---- IOService

bool
PDMS9133::start(IOService *provider)
{
	fInterface = OSDynamicCast(IOUSBInterface, provider);
	if (fInterface == NULL || !fInterface->open(this))
		return false;
	fDevice = fInterface->GetDevice();
	for (UInt8 i = 0; i < 32 && fOut == NULL; i++) {
		IOUSBPipe *p = fInterface->GetPipeObj(i);
		const IOUSBEndpointDescriptor *ed = p ? p->GetEndpointDescriptor() : NULL;
		if (ed != NULL && (ed->bmAttributes & 3) == kUSBBulk && !(ed->bEndpointAddress & 0x80))
			fOut = p;
	}
	if (fDevice == NULL || fOut == NULL) {
		IOLog("PDMS9133: no bulk out endpoint\n");
		goto fail;
	}
	fLock = IOLockAlloc();
	fXferLock = IOLockAlloc();
	if (fLock == NULL || fXferLock == NULL)
		goto fail;
	{
		size_t bytes = (size_t)kMaxW * kMaxH * 4, frame = kHdr + (size_t)kMaxW * kMaxH * 2 + 8;
		for (int i = 0; i < kBuffers; i++) {
			fBuffer[i] = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
			    kIODirectionInOut | kIOMemoryPhysicallyContiguous, round_page(bytes), 0xfffff000ULL);
			if (fBuffer[i] == NULL || fBuffer[i]->prepare() != kIOReturnSuccess)
				goto fail;
			bzero(fBuffer[i]->getBytesNoCopy(), bytes);
		}
		fFull = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionOut, frame);
		fShown = (uint32_t *)IOMallocAligned(bytes, PAGE_SIZE);
		if (fFull == NULL || fShown == NULL)
			goto fail;
		bzero(fShown, bytes);
	}
	fFront = kAperture;
	fMode = kDefaultMode;
	{
		uint32_t test = 0;
		fTest = PE_parse_boot_argn("pdms9133test", &test, sizeof(test)) && test != 0;
	}
	// the link carries half the chroma, so text on it is never drawn with coloured subpixels
	setProperty("PDSubpixelLayout", "none");
	nanoseconds_to_absolutetime(NSEC_PER_SEC / kHz, &fPeriod);

	{
		// what the chip says it is, then power, as at plug
		int id = readReg(0xff00);
		uint8_t pw[2] = { 0x01, 0x02 };
		writeReg(0x07, pw, 2);
		W1(0x03, 0x03);
		W1(0x05, 0x00);
		IOLog("PDMS9133: chip %02x, status %02x %02x\n", id, readReg(0x30), readReg(0x31));
		if (id < 0)
			goto fail;
	}
	if (!IOFramebuffer::start(provider))
		goto fail;
	{
		thread_t th;
		if (kernel_thread_start((thread_continue_t)&PDMS9133::workerEntry, this, &th) != KERN_SUCCESS)
			goto fail;
		thread_deallocate(th);
	}
	registerService();
	return true;
fail:
	fInterface->close(this);
	return false;
}

void
PDMS9133::stop(IOService *provider)
{
	if (fLock != NULL) {
		IOLockLock(fLock);
		fStop = true;
		thread_wakeup((event_t)&fDone);
		while (!fDone)
			IOLockSleep(fLock, (event_t)&fStop, THREAD_UNINT);
		IOLockUnlock(fLock);
	}
	IOLog("PDMS9133: stopped, %u stalls recovered, %u failed locks\n", fStalls, fRelocks);
	fInterface->close(this);
	IOFramebuffer::stop(provider);
}

void
PDMS9133::free(void)
{
	for (int i = 0; i < kBuffers; i++) {
		if (fBuffer[i] != NULL) {
			fBuffer[i]->complete();
			fBuffer[i]->release();
		}
	}
	OSSafeReleaseNULL(fFull);
	if (fShown != NULL)
		IOFreeAligned(fShown, (size_t)kMaxW * kMaxH * 4);
	if (fLock != NULL)
		IOLockFree(fLock);
	if (fXferLock != NULL)
		IOLockFree(fXferLock);
	IOFramebuffer::free();
}

// ---- IOFramebuffer

IOReturn
PDMS9133::registerForInterruptType(IOSelect interruptType, IOFBInterruptProc proc,
	OSObject *target, void *ref, void **interruptRef)
{
	if (interruptType != kIOFBConnectInterruptType)
		return kIOReturnUnsupported;
	fConnectProc = proc;
	fConnectTarget = target;
	fConnectRef = ref;
	*interruptRef = (void *)&fConnectProc;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133::unregisterInterrupt(void *interruptRef)
{
	if (interruptRef != (void *)&fConnectProc)
		return kIOReturnBadArgument;
	fConnectProc = NULL;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133::enableController()
{
	return kIOReturnSuccess;
}

const char *
PDMS9133::getPixelFormats()
{
	return IO32BitDirectPixels;
}

IOReturn
PDMS9133::getCurrentDisplayMode(IODisplayModeID *displayMode, IOIndex *depth)
{
	*displayMode = fMode;
	*depth = kDepth;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133::setDisplayMode(IODisplayModeID displayMode, IOIndex depth)
{
	if (depth != kDepth || displayMode < 1 || displayMode > (IODisplayModeID)kModeCount)
		return kIOReturnUnsupportedMode;
	IOLockLock(fLock);
	if (fMode != displayMode)
		fModeChanged = true;
	fMode = displayMode;
	fSeq++;
	IOLockUnlock(fLock);
	return kIOReturnSuccess;
}

IODeviceMemory *
PDMS9133::getApertureRange(IOPixelAperture aperture)
{
	if (aperture != kIOFBSystemAperture)
		return NULL;
	return IODeviceMemory::withRange(fBuffer[kAperture]->getPhysicalAddress(),
	    (IOPhysicalLength)width() * height() * 4);
}

IODeviceMemory *
PDMS9133::getVRAMRange(void)
{
	return getApertureRange(kIOFBSystemAperture);
}

IOReturn
PDMS9133::getInformationForDisplayMode(IODisplayModeID displayMode, IODisplayModeInformation *info)
{
	if (displayMode < 1 || displayMode > (IODisplayModeID)kModeCount)
		return kIOReturnUnsupportedMode;
	bzero(info, sizeof(*info));
	info->nominalWidth = sModes[displayMode - 1].width;
	info->nominalHeight = sModes[displayMode - 1].height;
	info->refreshRate = 60 << 16;
	info->maxDepthIndex = kDepth;
	return kIOReturnSuccess;
}

UInt64
PDMS9133::getPixelFormatsForDisplayMode(IODisplayModeID displayMode, IOIndex depth)
{
	return 0;
}

// XRGB8888, rows packed
IOReturn
PDMS9133::getPixelInformation(IODisplayModeID displayMode, IOIndex depth,
	IOPixelAperture aperture, IOPixelInformation *info)
{
	if (aperture != kIOFBSystemAperture || depth != kDepth || displayMode < 1 ||
	    displayMode > (IODisplayModeID)kModeCount)
		return kIOReturnUnsupportedMode;
	bzero(info, sizeof(*info));
	info->activeWidth = sModes[displayMode - 1].width;
	info->activeHeight = sModes[displayMode - 1].height;
	info->bytesPerRow = info->activeWidth * 4;
	strlcpy(info->pixelFormat, IO32BitDirectPixels, sizeof(info->pixelFormat));
	info->pixelType = kIORGBDirectPixels;
	info->componentMasks[0] = 0x00ff0000;
	info->componentMasks[1] = 0x0000ff00;
	info->componentMasks[2] = 0x000000ff;
	info->bitsPerPixel = 32;
	info->componentCount = 3;
	info->bitsPerComponent = 8;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133::getDisplayModes(IODisplayModeID *allDisplayModes)
{
	for (IOItemCount i = 0; i < kModeCount; i++)
		allDisplayModes[i] = i + 1;
	return kIOReturnSuccess;
}

IOItemCount
PDMS9133::getDisplayModeCount(void)
{
	return kModeCount;
}

// a finished frame, the caller held to 60 Hz; the worker sends it on its next tick
void
PDMS9133::flip(int buffer, uint64_t *seq, uint64_t *ns)
{
	uint64_t now = mach_absolute_time();

	if (fNextVblank > now) {
		assert_wait_deadline((event_t)&fNextVblank, THREAD_UNINT, fNextVblank);
		thread_block(THREAD_CONTINUE_NULL);
	}
	now = mach_absolute_time();
	fNextVblank = (fNextVblank > now - fPeriod ? fNextVblank : now) + fPeriod;
	IOLockLock(fLock);
	fFront = buffer;
	*seq = ++fSeq;
	IOLockUnlock(fLock);
	absolutetime_to_nanoseconds(now, ns);
}

void
PDMS9133::presenterGone(void)
{
	IOLockLock(fLock);
	fFront = kAperture;
	fSeq++;
	IOLockUnlock(fLock);
}

// ---- the presenter neuswc opens, the contract PDVirtualFramebuffer's has

#define kPresenterType	'pdpf'
enum {
	kPresenterGetInfo = 0,		// out: width, height, pitch, buffer count
	kPresenterFlip = 1,		// in: buffer, out: sequence, time in ns
	kPresenterMethodCount = 2,
};

class PDMS9133Client : public IOUserClient
{
	OSDeclareDefaultStructors(PDMS9133Client);

	PDMS9133 *fFramebuffer;

	static IOReturn getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn flip(OSObject *target, void *reference, IOExternalMethodArguments *args);

public:
	bool start(IOService *provider) override;
	IOReturn clientClose(void) override;
	IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
		IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;
};

OSDefineMetaClassAndStructors(PDMS9133Client, IOUserClient);

bool
PDMS9133Client::start(IOService *provider)
{
	fFramebuffer = OSDynamicCast(PDMS9133, provider);
	return fFramebuffer != NULL && IOUserClient::start(provider);
}

IOReturn
PDMS9133Client::clientClose(void)
{
	fFramebuffer->presenterGone();
	terminate();
	return kIOReturnSuccess;
}

IOReturn
PDMS9133Client::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	IOBufferMemoryDescriptor *b = fFramebuffer->buffer(type);

	if (b == NULL)
		return kIOReturnBadArgument;
	b->retain();
	*memory = b;
	*options = 0;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133Client::getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	PDMS9133 *fb = ((PDMS9133Client *)target)->fFramebuffer;

	args->scalarOutput[0] = fb->width();
	args->scalarOutput[1] = fb->height();
	args->scalarOutput[2] = fb->width() * 4;
	args->scalarOutput[3] = 2;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133Client::flip(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	PDMS9133 *fb = ((PDMS9133Client *)target)->fFramebuffer;
	uint64_t seq, ns;

	if (args->scalarInput[0] > 1)
		return kIOReturnBadArgument;
	fb->flip((int)args->scalarInput[0], &seq, &ns);
	args->scalarOutput[0] = seq;
	args->scalarOutput[1] = ns;
	return kIOReturnSuccess;
}

IOReturn
PDMS9133Client::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
	IOExternalMethodDispatch *dispatch, OSObject *target, void *reference)
{
	static const IOExternalMethodDispatch methods[kPresenterMethodCount] = {
		{ &PDMS9133Client::getInfo, 0, 0, 4, 0 },
		{ &PDMS9133Client::flip, 1, 0, 2, 0 },
	};

	if (selector >= kPresenterMethodCount)
		return kIOReturnBadArgument;
	return IOUserClient::externalMethod(selector, args,
		(IOExternalMethodDispatch *)&methods[selector], this, reference);
}

IOReturn
PDMS9133::newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler)
{
	if (type != kPresenterType)
		return IOFramebuffer::newUserClient(owningTask, securityID, type, handler);

	PDMS9133Client *client = OSTypeAlloc(PDMS9133Client);
	if (client == NULL)
		return kIOReturnNoMemory;
	if (!client->initWithTask(owningTask, securityID, type) || !client->attach(this) ||
	    !client->start(this)) {
		client->detach(this);
		client->release();
		return kIOReturnError;
	}
	*handler = client;
	return kIOReturnSuccess;
}
