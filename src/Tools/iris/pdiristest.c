// pdiristest.c - decodes test clips on the x13s's video decoder by every path an application has
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include "PDQcomIrisUser.h"
#include "pdvideod_proto.h"
#include "pdclip.h"

#define JOURNAL "/var/log/pdiristest.journal"
#define REPORT "machdep.pdiris_report"
#define TEST_SOCKET "/var/run/pdirisdec-test.sock"

enum { kMaxClips = 32, kMaxRuns = 4, kMaxTests = 96, kRunSeconds = 60 };
enum { kDirect, kSocket };
enum { kFail, kPass, kInfo };
// the ring wrap soak: 12000 frames put at least 576000 words into queue 1, over twice its 0x40000
#define kSoakClip "h264_640x360_baseline"
enum { kSoakFrames = 12000 };

// one clip going through one session
typedef struct {
	const PDClip *clip;
	int path;
	uint64_t handle;                // direct
	int fd;                         // socket
	uint32_t sid;
	int open, done, failed, drained;
	uint32_t next;                  // the next access unit to send
	uint32_t frames, badCrc, badPts, badSize;
	uint64_t t0, t1;                // first access unit sent, last frame received
	uint64_t crcNs, lastCrcNs;      // time spent in this tool's CRC-32, all of it and the last frame's
	char why[200];
} Run;

typedef struct {
	char name[112];
	int verdict;
	uint32_t frames, expected;
	double fps, ms, fpsNoCrc;
	char note[200];
} Result;

static int sJournal = -1;
static io_connect_t sConn;
static PDClip sClips[kMaxClips];
static int sClipCount;
static Result sResults[kMaxTests];
static int sResultCount;
static uint8_t *sFrame;
static const uint32_t sFrameCap = 1920 * 1088 * 3 / 2 + 4096;
static mach_timebase_info_data_t sTimebase;

// Everything goes to JOURNAL, flushed before each test, so a machine that hangs or resets still
// leaves the name of the test that did it. After a failed test the kernel's report is appended
static void
journal(const char *fmt, ...)
{
	char line[1400];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	printf("%s\n", line);
	fflush(stdout);
	strlcat(line, "\n", sizeof(line));
	if (sJournal >= 0 && write(sJournal, line, strlen(line)) < 0)
		fprintf(stderr, "pdiristest: " JOURNAL ": %s\n", strerror(errno));
}

static void
journalFlush(void)
{
	if (sJournal < 0)
		return;
	if (fcntl(sJournal, F_FULLFSYNC) != 0)
		fsync(sJournal);
	sync();
}

// the kernel's report: the packet log of the sessions since the first of them opened
static void
journalReport(void)
{
	size_t len = 0;

	if (sysctlbyname(REPORT, NULL, &len, NULL, 0) != 0)
		return;
	len += 4096;
	char *text = calloc(1, len + 1);
	if (text != NULL && sysctlbyname(REPORT, text, &len, NULL, 0) == 0) {
		text[len] = 0;
		for (char *line = text, *next; line != NULL && *line != 0; line = next) {
			next = strchr(line, '\n');
			if (next != NULL)
				*next++ = 0;
			journal("  kernel: %s", line);
		}
	}
	free(text);
	journalFlush();
}

static uint64_t
nowNs(void)
{
	return mach_absolute_time() * sTimebase.numer / sTimebase.denom;
}

static const PDClip *
findClip(const char *name)
{
	for (int i = 0; i < sClipCount; i++)
		if (strcmp(sClips[i].name, name) == 0)
			return &sClips[i];
	return NULL;
}

static uint32_t
codecFourcc(uint32_t codec)
{
	return codec == kPDIrisCodecH264 ? 0x61766331u : codec == kPDIrisCodecHEVC ? 0x68766331u : 0x76703039u;
}

// the driver's view: whether the firmware runs and how many sessions are open
static void
driverInfo(uint64_t info[6])
{
	uint32_t n = 6;

	memset(info, 0, 6 * sizeof(uint64_t));
	if (sConn != 0)
		IOConnectCallMethod(sConn, kPDIrisInfo, NULL, 0, NULL, 0, info, &n, NULL, NULL);
}

static void
runFail(Run *r, const char *fmt, ...)
{
	va_list ap;

	if (r->failed)
		return;
	va_start(ap, fmt);
	vsnprintf(r->why, sizeof(r->why), fmt, ap);
	va_end(ap);
	r->failed = r->done = 1;
	journal("  %s: FAILED: %s", r->clip->name, r->why);
}

// one decoded frame against the clip: size, CRC-32, presentation order and timestamp
static void
checkFrame(Run *r, uint32_t w, uint32_t h, int64_t pts, const uint8_t *data, uint32_t bytes)
{
	const PDClip *c = r->clip;
	uint32_t n = r->frames++;

	r->t1 = nowNs();
	if (n >= c->frames) {
		runFail(r, "more frames than the clip has (%u)", c->frames);
		return;
	}
	if (w != c->frameW[n] || h != c->frameH[n] || bytes != pdclip_nv12_bytes(w, h)) {
		r->badSize++;
		journal("  %s: frame %u is %ux%u, %u bytes, expected %ux%u", c->name, n, w, h, bytes, c->frameW[n], c->frameH[n]);
		return;
	}
	uint64_t c0 = nowNs();
	uint32_t crc = pdclip_crc32(0, data, bytes);
	r->lastCrcNs = nowNs() - c0;
	r->crcNs += r->lastCrcNs;
	if (crc != c->frameCrc[n]) {
		r->badCrc++;
		journal("  %s: frame %u crc32 %08x, expected %08x", c->name, n, crc, c->frameCrc[n]);
	}
	if (pts != c->framePts[n]) {
		r->badPts++;
		journal("  %s: frame %u pts %lld, expected %lld", c->name, n, (long long)pts, (long long)c->framePts[n]);
	}
}

// ---- direct: the user client

// every frame that is ready now. 1 once the session says no more will come
static int
directFrames(Run *r, uint32_t waitMs)
{
	for (;;) {
		uint64_t in[2] = { r->handle, waitMs }, out[6] = { 0 };
		uint32_t outCount = 6;
		size_t size = sFrameCap;
		kern_return_t kr = IOConnectCallMethod(sConn, kPDIrisFrame, in, 2, NULL, 0, out, &outCount, sFrame, &size);

		if (kr != KERN_SUCCESS) {
			runFail(r, "frame call returned 0x%x after %u frames", kr, r->frames);
			return 1;
		}
		if (out[0] == kPDIrisFrameEnd)
			return 1;
		if (out[0] != kPDIrisFrameReady)
			return 0;
		checkFrame(r, (uint32_t)out[2], (uint32_t)out[3], (int64_t)out[1], sFrame, (uint32_t)out[4]);
		if (r->failed)
			return 1;
		waitMs = 0;
	}
}

static void
directStep(Run *r)
{
	const PDClip *c = r->clip;

	if (r->next < c->units) {
		uint64_t in[3] = { r->handle, (uint64_t)c->unitPts[r->next], 0 };
		kern_return_t kr;

		if (r->next == 0)
			r->t0 = nowNs();
		kr = IOConnectCallMethod(sConn, kPDIrisDecode, in, 3, c->unit[r->next], c->unitLen[r->next], NULL, NULL, NULL, NULL);
		if (kr == KERN_SUCCESS)
			r->next++;
		else if (kr != kIOReturnNoSpace) {
			runFail(r, "decode call returned 0x%x at access unit %u", kr, r->next);
			return;
		}
		directFrames(r, 0);
	} else if (!r->drained) {
		uint64_t in[1] = { r->handle };
		kern_return_t kr = IOConnectCallMethod(sConn, kPDIrisDrain, in, 1, NULL, 0, NULL, NULL, NULL, NULL);

		if (kr == KERN_SUCCESS)
			r->drained = 1;
		else if (kr != kIOReturnTimeout) {
			runFail(r, "drain call returned 0x%x", kr);
			return;
		}
		directFrames(r, 0);
	} else if (directFrames(r, 20)) {
		r->done = 1;
	}
}

// ---- socket: pdirisdec, as VideoToolbox talks to it

static int
readFull(int fd, void *buf, size_t n)
{
	uint8_t *p = buf;

	while (n > 0) {
		ssize_t got = read(fd, p, n);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return -1;
		p += got;
		n -= (size_t)got;
	}
	return 0;
}

static int
writeFull(int fd, const void *buf, size_t n)
{
	const uint8_t *p = buf;

	while (n > 0) {
		ssize_t put = write(fd, p, n);
		if (put < 0 && errno == EINTR)
			continue;
		if (put <= 0)
			return -1;
		p += put;
		n -= (size_t)put;
	}
	return 0;
}

static int
sockRequest(int fd, uint32_t op, uint32_t sid, const void *head, uint32_t headLen, const void *data, uint32_t dataLen)
{
	pdvd_req_hdr_t req = { PDVD_MAGIC, op, sid, headLen + dataLen };

	if (writeFull(fd, &req, sizeof(req)) < 0 || (headLen > 0 && writeFull(fd, head, headLen) < 0) ||
	    (dataLen > 0 && writeFull(fd, data, dataLen) < 0))
		return -1;
	return 0;
}

// a response with frames: each checked. 0, or -1 with the run failed
static int
sockFrames(Run *r, const char *what)
{
	pdvd_resp_hdr_t resp;

	if (readFull(r->fd, &resp, sizeof(resp)) < 0 || resp.magic != PDVD_MAGIC || resp.payload_len > PDVD_MAX_PAYLOAD) {
		runFail(r, "%s: no answer from pdirisdec", what);
		return -1;
	}
	// one receive buffer for every answer, as a player would keep one
	static uint8_t *payload;
	static uint32_t cap;
	if (resp.payload_len > cap) {
		uint8_t *grown = realloc(payload, resp.payload_len);
		if (grown == NULL) {
			runFail(r, "%s: no memory for %u bytes", what, resp.payload_len);
			return -1;
		}
		payload = grown;
		cap = resp.payload_len;
	}
	if (resp.payload_len > 0 && readFull(r->fd, payload, resp.payload_len) < 0) {
		runFail(r, "%s: the answer was cut short", what);
		return -1;
	}
	size_t off = 0;
	for (uint32_t i = 0; i < resp.aux && !r->failed; i++) {
		pdvd_frame_hdr_t fh;

		if (resp.payload_len - off < sizeof(fh)) {
			runFail(r, "%s: %u frames announced, %u present", what, resp.aux, i);
			break;
		}
		memcpy(&fh, payload + off, sizeof(fh));
		off += sizeof(fh);
		if (fh.data_len > resp.payload_len - off || fh.y_stride != fh.width || fh.uv_stride != ((fh.width + 1) & ~1u)) {
			runFail(r, "%s: frame %u: %u bytes, strides %u and %u for %ux%u", what, r->frames, fh.data_len, fh.y_stride,
			    fh.uv_stride, fh.width, fh.height);
			break;
		}
		checkFrame(r, fh.width, fh.height, fh.pts, payload + off, fh.data_len);
		off += fh.data_len;
	}
	if (resp.status != 0 && !r->failed)
		runFail(r, "%s: pdirisdec answered status %d after %u frames", what, resp.status, r->frames);
	return r->failed ? -1 : 0;
}

static void
sockStep(Run *r)
{
	const PDClip *c = r->clip;

	if (r->next < c->units) {
		pdvd_decode_req_t dr = { c->unitPts[r->next], 0, c->unitLen[r->next] };

		if (r->next == 0)
			r->t0 = nowNs();
		if (sockRequest(r->fd, PDVD_OP_DECODE, r->sid, &dr, sizeof(dr), c->unit[r->next], c->unitLen[r->next]) < 0) {
			runFail(r, "the decode request could not be sent at access unit %u", r->next);
			return;
		}
		char what[48];
		snprintf(what, sizeof(what), "access unit %u", r->next);
		if (sockFrames(r, what) == 0)
			r->next++;
	} else {
		if (sockRequest(r->fd, PDVD_OP_FLUSH, r->sid, NULL, 0, NULL, 0) < 0) {
			runFail(r, "the flush request could not be sent");
			return;
		}
		sockFrames(r, "flush");
		r->done = 1;
	}
}

// ---- one session of either path

static void
step(Run *r)
{
	if (r->done)
		return;
	if (r->path == kDirect)
		directStep(r);
	else
		sockStep(r);
	if (!r->done && r->t0 != 0 && nowNs() - r->t0 > (uint64_t)kRunSeconds * 1000000000ull)
		runFail(r, "not finished after %d s: %u of %u access units sent, %u of %u frames", kRunSeconds, r->next, r->clip->units,
		    r->frames, r->clip->frames);
}

static int
openRun(Run *r, const PDClip *c, int path, uint32_t flags)
{
	memset(r, 0, sizeof(*r));
	r->clip = c;
	r->path = path;
	r->fd = -1;
	if (path == kDirect) {
		uint64_t in[4] = { c->codec, c->width, c->height, flags }, out[1] = { 0 };
		uint32_t outCount = 1;
		kern_return_t kr = IOConnectCallMethod(sConn, kPDIrisOpen, in, 4, NULL, 0, out, &outCount, NULL, NULL);

		if (kr != KERN_SUCCESS) {
			runFail(r, "open returned 0x%x", kr);
			return -1;
		}
		r->handle = out[0];
	} else {
		struct sockaddr_un sa;
		pdvd_create_req_t cr = { codecFourcc(c->codec), c->width, c->height, 0 };
		pdvd_resp_hdr_t resp;

		memset(&sa, 0, sizeof(sa));
		sa.sun_family = AF_UNIX;
		strlcpy(sa.sun_path, TEST_SOCKET, sizeof(sa.sun_path));
		if ((r->fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0 || connect(r->fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
			runFail(r, "cannot connect to " TEST_SOCKET " (%s): is pdirisdec running?", strerror(errno));
			return -1;
		}
		if (sockRequest(r->fd, PDVD_OP_CREATE_SESSION, 0, &cr, sizeof(cr), NULL, 0) < 0 || readFull(r->fd, &resp, sizeof(resp)) < 0 ||
		    resp.magic != PDVD_MAGIC) {
			runFail(r, "pdirisdec did not answer the session request");
			return -1;
		}
		if (resp.status != 0 || resp.aux == 0) {
			runFail(r, "pdirisdec refused the session: status %d", resp.status);
			return -1;
		}
		r->sid = resp.aux;
	}
	r->open = 1;
	return 0;
}

static void
closeRun(Run *r)
{
	if (r->open && r->path == kDirect) {
		uint64_t in[1] = { r->handle };

		if (IOConnectCallMethod(sConn, kPDIrisClose, in, 1, NULL, 0, NULL, NULL, NULL, NULL) != KERN_SUCCESS)
			journal("  %s: close failed", r->clip->name);
	} else if (r->open) {
		pdvd_resp_hdr_t resp;

		if (sockRequest(r->fd, PDVD_OP_DESTROY_SESSION, r->sid, NULL, 0, NULL, 0) < 0 || readFull(r->fd, &resp, sizeof(resp)) < 0)
			journal("  %s: close failed", r->clip->name);
	}
	if (r->fd >= 0)
		close(r->fd);
	r->fd = -1;
	r->open = 0;
}

static Result *
newResult(const char *test, const char *clip)
{
	Result *res = &sResults[sResultCount < kMaxTests ? sResultCount++ : kMaxTests - 1];

	memset(res, 0, sizeof(*res));
	snprintf(res->name, sizeof(res->name), "%s: %s", test, clip);
	return res;
}

// the verdict of one run into the result table. With info set the outcome is reported, not judged
static int
record(const char *test, Run *r, int info)
{
	const PDClip *c = r->clip;
	Result *res = newResult(test, c->name);
	double ms = r->t1 > r->t0 ? (double)(r->t1 - r->t0) / 1e6 : 0;

	res->frames = r->frames;
	res->expected = c->frames;
	res->ms = ms;
	res->fps = ms > 0 ? r->frames * 1000.0 / ms : 0;
	// the same time without this tool's CRC-32, each frame's measured: the last frame's comes after t1
	uint64_t crcIn = r->crcNs - r->lastCrcNs;
	double msNoCrc = r->t1 > r->t0 + crcIn ? (double)(r->t1 - r->t0 - crcIn) / 1e6 : 0;
	res->fpsNoCrc = msNoCrc > 0 ? r->frames * 1000.0 / msNoCrc : 0;
	int pass = !r->failed && r->frames == c->frames && r->badCrc == 0 && r->badPts == 0 && r->badSize == 0;
	res->verdict = info ? kInfo : pass ? kPass : kFail;
	if (r->failed)
		snprintf(res->note, sizeof(res->note), "%s%s", r->why, r->badCrc + r->badPts + r->badSize ? ", frames wrong before" : "");
	else if (!pass)
		snprintf(res->note, sizeof(res->note), "%u wrong crc, %u wrong pts, %u wrong size", r->badCrc, r->badPts, r->badSize);
	journal("  %s: %s, %u of %u frames, %.1f ms, %.1f frames/s, %.1f frames/s without the CRC (%.1f ms of CRC)%s%s", res->name,
	    res->verdict == kInfo ? "INFO" : pass ? "PASS" : "FAIL", res->frames, res->expected, res->ms, res->fps, res->fpsNoCrc,
	    (double)crcIn / 1e6, res->note[0] != 0 ? ", " : "", res->note);
	return pass;
}

// n clips at once, each in its own session, taking turns one access unit at a time. With late > 0
// the last clip's session is opened only after the first has sent that many access units, runs to
// its end and is closed while the first is still in mid-stream
static int
test(const char *name, const char *const *clips, int n, int path, uint32_t flags, uint32_t late, int info)
{
	Run runs[kMaxRuns];
	int started[kMaxRuns] = { 0 }, ok = 1;

	journal("about to: %s (%s)", name, path == kDirect ? "user client" : "pdirisdec socket");
	journalFlush();
	for (int i = 0; i < n; i++) {
		const PDClip *c = findClip(clips[i]);

		if (c == NULL) {
			journal("  %s: no such clip in " PDCLIP_DIR, clips[i]);
			newResult(name, clips[i])->verdict = kFail;
			strlcpy(sResults[sResultCount - 1].note, "clip missing", sizeof(sResults[0].note));
			n = i;
			ok = 0;
			break;
		}
		memset(&runs[i], 0, sizeof(runs[i]));
		runs[i].clip = c;
		runs[i].fd = -1;
		if (late == 0 || i < n - 1) {
			openRun(&runs[i], c, path, flags);
			started[i] = 1;
		}
	}
	for (int busy = 1; busy;) {
		busy = 0;
		for (int i = 0; i < n; i++) {
			if (!started[i]) {
				if (runs[0].next < late && !runs[0].done) {
					busy = 1;
					continue;
				}
				journal("  opening %s while %s is at access unit %u", runs[i].clip->name, runs[0].clip->name, runs[0].next);
				openRun(&runs[i], runs[i].clip, path, flags);
				started[i] = 1;
				// the late session runs alone to its end, the first one waiting in mid-stream
				while (!runs[i].done)
					step(&runs[i]);
				closeRun(&runs[i]);
				journal("  %s closed while %s is at access unit %u", runs[i].clip->name, runs[0].clip->name, runs[0].next);
			}
			step(&runs[i]);
			if (!runs[i].done)
				busy = 1;
		}
	}
	for (int i = 0; i < n; i++) {
		closeRun(&runs[i]);
		if (!record(name, &runs[i], info))
			ok = 0;
	}
	if (!ok) {
		journal("  the kernel's report follows");
		journalReport();
	}
	journal("done: %s: %s", name, info ? "INFO" : ok ? "PASS" : "FAIL");
	journalFlush();
	return ok;
}

static int
one(const char *name, const char *clip, int path)
{
	const char *list[1] = { clip };

	return test(name, list, 1, path, 0, 0, 0);
}

// ---- vt: VideoToolbox, loaded at run time so that the tool runs where it is absent

#pragma pack(push, 4)
typedef struct {
	int64_t value;
	int32_t timescale;
	uint32_t flags;
	int64_t epoch;
} VtTime;
#pragma pack(pop)
typedef struct {
	VtTime duration, pts, dts;
} VtTiming;
typedef void (*VtCallback)(void *, void *, int32_t, uint32_t, void *, VtTime, VtTime);
typedef struct {
	VtCallback cb;
	void *refcon;
} VtCallbackRecord;

static struct {
	int32_t (*fmtFromH264)(CFAllocatorRef, size_t, const uint8_t *const *, const size_t *, int, void **);
	int32_t (*fmtFromHEVC)(CFAllocatorRef, size_t, const uint8_t *const *, const size_t *, int, CFDictionaryRef, void **);
	int32_t (*fmtCreate)(CFAllocatorRef, uint32_t, int32_t, int32_t, CFDictionaryRef, void **);
	int32_t (*blockCreate)(CFAllocatorRef, void *, size_t, CFAllocatorRef, const void *, size_t, size_t, uint32_t, void **);
	int32_t (*sampleCreate)(CFAllocatorRef, void *, Boolean, void *, void *, void *, CFIndex, CFIndex, const VtTiming *, CFIndex,
	    const size_t *, void **);
	int32_t (*sessionCreate)(CFAllocatorRef, void *, CFDictionaryRef, CFDictionaryRef, const void *, void **);
	int32_t (*decode)(void *, void *, uint32_t, void *, uint32_t *);
	int32_t (*finish)(void *);
	void (*invalidate)(void *);
	int32_t (*lock)(void *, uint64_t);
	int32_t (*unlock)(void *, uint64_t);
	void *(*plane)(void *, size_t);
	size_t (*rowBytes)(void *, size_t);
	size_t (*width)(void *);
	size_t (*height)(void *);
	uint32_t (*format)(void *);
} vt;

static Run *sVtRun;

static void *
vtSym(void *lib, const char *name, char *missing, size_t len)
{
	void *p = lib != NULL ? dlsym(lib, name) : NULL;

	if (p == NULL && missing[0] == 0)
		strlcpy(missing, name, len);
	return p;
}

static int
vtLoad(char *missing, size_t len)
{
	void *cm = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_NOW);
	void *cv = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_NOW);
	void *vtb = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW);

	missing[0] = 0;
	if (cm == NULL || cv == NULL || vtb == NULL) {
		strlcpy(missing, cm == NULL ? "CoreMedia.framework" : cv == NULL ? "CoreVideo.framework" : "VideoToolbox.framework", len);
		return -1;
	}
	vt.fmtFromH264 = vtSym(cm, "CMVideoFormatDescriptionCreateFromH264ParameterSets", missing, len);
	// optional: an older CoreMedia has none, and only the HEVC tests need it
	vt.fmtFromHEVC = dlsym(cm, "CMVideoFormatDescriptionCreateFromHEVCParameterSets");
	vt.fmtCreate = vtSym(cm, "CMVideoFormatDescriptionCreate", missing, len);
	vt.blockCreate = vtSym(cm, "CMBlockBufferCreateWithMemoryBlock", missing, len);
	vt.sampleCreate = vtSym(cm, "CMSampleBufferCreate", missing, len);
	vt.sessionCreate = vtSym(vtb, "VTDecompressionSessionCreate", missing, len);
	vt.decode = vtSym(vtb, "VTDecompressionSessionDecodeFrame", missing, len);
	vt.finish = vtSym(vtb, "VTDecompressionSessionFinishDelayedFrames", missing, len);
	vt.invalidate = vtSym(vtb, "VTDecompressionSessionInvalidate", missing, len);
	vt.lock = vtSym(cv, "CVPixelBufferLockBaseAddress", missing, len);
	vt.unlock = vtSym(cv, "CVPixelBufferUnlockBaseAddress", missing, len);
	vt.plane = vtSym(cv, "CVPixelBufferGetBaseAddressOfPlane", missing, len);
	vt.rowBytes = vtSym(cv, "CVPixelBufferGetBytesPerRowOfPlane", missing, len);
	vt.width = vtSym(cv, "CVPixelBufferGetWidth", missing, len);
	vt.height = vtSym(cv, "CVPixelBufferGetHeight", missing, len);
	vt.format = vtSym(cv, "CVPixelBufferGetPixelFormatType", missing, len);
	return missing[0] == 0 ? 0 : -1;
}

static void
vtOutput(void *ref, void *frameRef, int32_t status, uint32_t info, void *image, VtTime pts, VtTime dur)
{
	Run *r = sVtRun;

	(void)ref;
	(void)frameRef;
	(void)info;
	(void)dur;
	if (r == NULL || r->failed)
		return;
	if (status != 0 || image == NULL) {
		runFail(r, "VideoToolbox handed back status %d without a picture after %u frames", status, r->frames);
		return;
	}
	uint32_t w = (uint32_t)vt.width(image), h = (uint32_t)vt.height(image), fmt = vt.format(image);
	if (fmt != 0x34323076u /* 420v */ || w > 4096 || h > 4096) {
		runFail(r, "VideoToolbox picture %ux%u in format 0x%08x, not 420v", w, h, fmt);
		return;
	}
	vt.lock(image, 1);
	const uint8_t *y = vt.plane(image, 0), *uv = vt.plane(image, 1);
	size_t ys = vt.rowBytes(image, 0), uvs = vt.rowBytes(image, 1);
	uint32_t cw = (w + 1) & ~1u, ch = (h + 1) / 2, at = 0;
	for (uint32_t row = 0; row < h && y != NULL; row++, at += w)
		memcpy(sFrame + at, y + row * ys, w);
	for (uint32_t row = 0; row < ch && uv != NULL; row++, at += cw)
		memcpy(sFrame + at, uv + row * uvs, cw);
	vt.unlock(image, 1);
	int64_t ns = pts.timescale > 0 ? pts.value * (1000000000 / pts.timescale) : -1;
	checkFrame(r, w, h, ns, sFrame, y != NULL && uv != NULL ? at : 0);
}

static int
nalType(uint32_t codec, uint8_t first)
{
	return codec == kPDIrisCodecHEVC ? (first >> 1) & 0x3f : first & 0x1f;
}

// parameter sets (the SPS and PPS of H.264, the VPS, SPS and PPS of HEVC) and access unit delimiters: an mp4 keeps
// the first in the sample description (avcC, hvcC) and has no use for the second
static int
outOfBand(uint32_t codec, int type)
{
	return codec == kPDIrisCodecHEVC ? type >= 32 && type <= 35 : type >= 7 && type <= 9;
}

// an H.264 or HEVC clip through VideoToolbox as an mp4 player gives it: the parameter sets in a
// format description (avcC, hvcC), each access unit as length-prefixed NAL units without parameter
// sets or delimiters in a sample buffer with its timing. A VP9 clip as a webm player gives it: a
// 'vp09' description of the clip's size and each frame as it is
static int
vtTest2(const char *name, const char *clipName, int inBand);

static int
vtTest(const char *name, const char *clipName)
{
	return vtTest2(name, clipName, 0);
}

// inBand: parameter sets stay in the samples too (as avc3 and hev1 carry them), which a stream that
// changes its picture size in mid-stream needs: its new SPS and PPS are not in the description
static int
vtTest2(const char *name, const char *clipName, int inBand)
{
	const PDClip *c = findClip(clipName);
	Run run;
	char missing[96];
	void *fmt = NULL, *session = NULL;
	uint64_t info[6];

	journal("about to: %s (VideoToolbox)", name);
	journalFlush();
	memset(&run, 0, sizeof(run));
	run.fd = -1;
	if (c == NULL) {
		journal("  %s: no such clip", clipName);
		return 0;
	}
	run.clip = c;
	if (vtLoad(missing, sizeof(missing)) != 0) {
		runFail(&run, "VideoToolbox cannot be used here: %s is missing", missing);
		record(name, &run, 0);
		return 0;
	}

	// the parameter sets of the first access unit
	const uint8_t *sets[8];
	size_t sizes[8];
	size_t nsets = 0;
	const uint8_t *p = c->unit[0], *end = p + c->unitLen[0];
	for (const uint8_t *q = p; q + 3 < end; q++) {
		if (q[0] != 0 || q[1] != 0 || q[2] != 1)
			continue;
		const uint8_t *nal = q + 3, *next = nal;
		while (next + 3 <= end && !(next[0] == 0 && next[1] == 0 && (next[2] == 1 || (next[2] == 0 && next + 3 < end && next[3] == 1))))
			next++;
		if (next + 3 > end)
			next = end;
		int t = nalType(c->codec, nal[0]);
		if (outOfBand(c->codec, t) && t != (c->codec == kPDIrisCodecHEVC ? 35 : 9) && nsets < 8) {
			sets[nsets] = nal;
			sizes[nsets++] = (size_t)(next - nal);
		}
		q = next - 1;
	}
	int32_t st = -1;
	if (c->codec == kPDIrisCodecVP9)
		st = vt.fmtCreate(NULL, 0x76703039u /* vp09 */, (int32_t)c->width, (int32_t)c->height, NULL, &fmt);
	else if (c->codec == kPDIrisCodecH264)
		st = vt.fmtFromH264(NULL, nsets, sets, sizes, 4, &fmt);
	else if (c->codec == kPDIrisCodecHEVC && vt.fmtFromHEVC != NULL)
		st = vt.fmtFromHEVC(NULL, nsets, sets, sizes, 4, NULL, &fmt);
	if (st != 0 || fmt == NULL) {
		runFail(&run, "no format description from the clip's %zu parameter sets (%d)%s", nsets, st,
		    c->codec == kPDIrisCodecHEVC && vt.fmtFromHEVC == NULL ? ": CoreMedia has no CMVideoFormatDescriptionCreateFromHEVCParameterSets" : "");
		record(name, &run, 0);
		return 0;
	}
	VtCallbackRecord rec = { vtOutput, NULL };
	st = vt.sessionCreate(NULL, fmt, NULL, NULL, &rec, &session);
	if (st != 0 || session == NULL) {
		runFail(&run, "VTDecompressionSessionCreate returned %d: no decoder (is pdirisdec running?)", st);
		CFRelease(fmt);
		record(name, &run, 0);
		return 0;
	}
	sVtRun = &run;
	uint8_t *avcc = malloc(c->unitLen[0] * 2 + 1024);
	for (uint32_t i = 0; i < c->units && !run.failed; i++) {
		// Annex B to 4-byte lengths
		size_t len = 0;
		const uint8_t *s = c->unit[i], *e = s + c->unitLen[i];
		uint8_t *buf = realloc(avcc, c->unitLen[i] * 2 + 1024);
		if (buf == NULL)
			break;
		avcc = buf;
		if (c->codec == kPDIrisCodecVP9) {
			memcpy(avcc, s, c->unitLen[i]);
			len = c->unitLen[i];
		}
		for (const uint8_t *q = s; c->codec != kPDIrisCodecVP9 && q + 3 <= e;) {
			if (!(q[0] == 0 && q[1] == 0 && q[2] == 1)) {
				q++;
				continue;
			}
			const uint8_t *nal = q + 3, *next = nal;
			while (next + 3 <= e && !(next[0] == 0 && next[1] == 0 && next[2] == 1))
				next++;
			if (next + 3 > e)
				next = e;
			const uint8_t *stop = next;
			while (stop > nal && stop < e && stop[-1] == 0)
				stop--;         // the leading zero of a four-byte start code
			uint32_t n = (uint32_t)(stop - nal);
			int t = n > 0 ? nalType(c->codec, nal[0]) : 0;
			if (n == 0 || (outOfBand(c->codec, t) && (!inBand || t == (c->codec == kPDIrisCodecHEVC ? 35 : 9)))) {
				q = next;
				continue;
			}
			avcc[len] = n >> 24;
			avcc[len + 1] = n >> 16;
			avcc[len + 2] = n >> 8;
			avcc[len + 3] = n;
			memcpy(avcc + len + 4, nal, n);
			len += 4 + n;
			q = next;
		}
		void *block = NULL, *sample = NULL;
		VtTiming timing = { { 1, 30, 1, 0 }, { c->unitPts[i], 1000000000, 1, 0 }, { 0, 0, 0, 0 } };
		if (i == 0)
			run.t0 = nowNs();
		if (vt.blockCreate(NULL, avcc, len, kCFAllocatorNull, NULL, 0, len, 0, &block) != 0 ||
		    vt.sampleCreate(NULL, block, 1, NULL, NULL, fmt, 1, 1, &timing, 1, &len, &sample) != 0) {
			runFail(&run, "no sample buffer for access unit %u", i);
		} else {
			uint32_t flags = 0;
			st = vt.decode(session, sample, 0, NULL, &flags);
			if (st != 0)
				runFail(&run, "VTDecompressionSessionDecodeFrame returned %d at access unit %u", st, i);
		}
		if (sample != NULL)
			CFRelease(sample);
		if (block != NULL)
			CFRelease(block);
		if (i == 0) {
			driverInfo(info);
			journal("  after the first access unit the driver has %llu session(s) open: %s", info[5],
			    info[5] > 0 ? "VideoToolbox is on pdirisdec" : "VideoToolbox is NOT using the hardware");
			if (info[5] == 0)
				runFail(&run, "VideoToolbox decodes through another backend, not pdirisdec");
		}
	}
	if (!run.failed && (st = vt.finish(session)) != 0)
		runFail(&run, "VTDecompressionSessionFinishDelayedFrames returned %d", st);
	sVtRun = NULL;
	vt.invalidate(session);
	CFRelease(session);
	CFRelease(fmt);
	free(avcc);
	int ok = record(name, &run, 0);
	if (!ok)
		journalReport();
	journal("done: %s: %s", name, ok ? "PASS" : "FAIL");
	journalFlush();
	return ok;
}

// ---- what the socket path costs per 1080p frame, measured here on this machine, so that the gap
// between the D and S tests can be put down to its parts: a copy, a fresh allocation touched page by
// page, the CRC every test computes, and a frame through a Unix socket at the default send buffer
// and at the 4 MB pdirisdec asks for

static double
perFrameMs(uint64_t ns, int n)
{
	return (double)ns / 1e6 / n;
}

static double
socketMs(int buf, int n, uint32_t bytes, int *gotBuf)
{
	int sv[2];
	char *a = malloc(bytes), *b = malloc(bytes);
	socklen_t len = sizeof(*gotBuf);

	if (a == NULL || b == NULL || socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
		free(a);
		free(b);
		return -1;
	}
	if (buf > 0) {
		setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &buf, sizeof(buf));
		setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &buf, sizeof(buf));
	}
	*gotBuf = 0;
	getsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, gotBuf, &len);
	memset(a, 1, bytes);
	memset(b, 2, bytes);
	pid_t pid = fork();
	if (pid == 0) {
		char c;
		for (int i = 0; i < n; i++)
			if (readFull(sv[0], &c, 1) < 0 || writeFull(sv[0], a, bytes) < 0)
				break;
		_exit(0);
	}
	uint64_t t0 = nowNs();
	for (int i = 0; i < n; i++)
		if (writeFull(sv[1], "x", 1) < 0 || readFull(sv[1], b, bytes) < 0)
			break;
	uint64_t t1 = nowNs();
	close(sv[0]);
	close(sv[1]);
	waitpid(pid, NULL, 0);
	free(a);
	free(b);
	return perFrameMs(t1 - t0, n);
}

static void
costTest(void)
{
	const uint32_t bytes = pdclip_nv12_bytes(1920, 1080);
	const int n = 30;
	uint8_t *a = malloc(bytes), *b = malloc(bytes);
	uint64_t t0, t1;
	int sndDefault = 0, snd4 = 0;
	volatile uint32_t sink = 0;

	journal("about to: P1 the costs of the socket path per 1080p frame (%u bytes), %d repeats each", bytes, n);
	journalFlush();
	if (a == NULL || b == NULL) {
		free(a);
		free(b);
		return;
	}
	memset(a, 3, bytes);
	memset(b, 4, bytes);
	t0 = nowNs();
	for (int i = 0; i < n; i++) {
		a[i] ^= 1;
		memcpy(b, a, bytes);
	}
	t1 = nowNs();
	double copy = perFrameMs(t1 - t0, n);
	t0 = nowNs();
	for (int i = 0; i < n; i++) {
		uint8_t *f = malloc(bytes);
		if (f == NULL)
			break;
		for (uint32_t k = 0; k < bytes; k += 4096)
			f[k] = (uint8_t)k;
		sink += f[bytes / 2];
		free(f);
	}
	t1 = nowNs();
	double fresh = perFrameMs(t1 - t0, n);
	t0 = nowNs();
	for (int i = 0; i < n; i++)
		sink += pdclip_crc32(0, a, bytes);
	t1 = nowNs();
	double crc = perFrameMs(t1 - t0, n);
	double sockDefault = socketMs(0, n, bytes, &sndDefault), sock4 = socketMs(4 << 20, n, bytes, &snd4);
	journal("  memcpy %.2f ms, a fresh allocation with every page touched %.2f ms, CRC-32 %.2f ms", copy, fresh, crc);
	journal("  through a Unix socket: %.2f ms at the default send buffer (%d bytes), %.2f ms at 4 MB (%d bytes)", sockDefault,
	    sndDefault, sock4, snd4);
	Result *res = newResult("P1 socket path costs per 1080p frame", "measured");
	res->verdict = kInfo;
	snprintf(res->note, sizeof(res->note), "copy %.2f, fresh alloc %.2f, crc %.2f, socket %.2f (default) %.2f (4 MB) ms", copy, fresh,
	    crc, sockDefault, sock4);
	free(a);
	free(b);
	(void)sink;
	journalFlush();
}

// ---- pdirisdec itself: whom it runs as, and what one uid may hold of it

static Result *
daemonResult(const char *name, const char *what, int pass, const char *fmt, ...)
{
	Result *res = newResult(name, what);
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(res->note, sizeof(res->note), fmt, ap);
	va_end(ap);
	res->verdict = pass ? kPass : kFail;
	journal("  %s: %s, %s", res->name, pass ? "PASS" : "FAIL", res->note);
	journal("done: %s: %s", name, pass ? "PASS" : "FAIL");
	journalFlush();
	return res;
}

// U1: once the driver and the sockets are open, pdirisdec runs as _pdirisdec, not root
static void
userTest(const char *name)
{
	int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
	size_t size = 0;
	struct kinfo_proc *procs = NULL;
	struct passwd *pw = getpwnam("_pdirisdec");
	int found = 0, pass = 0;
	uid_t euid = 0, ruid = 0;

	journal("about to: %s", name);
	journalFlush();
	if (sysctl(mib, 3, NULL, &size, NULL, 0) == 0 && (procs = malloc(size += 16 * sizeof(*procs))) != NULL &&
	    sysctl(mib, 3, procs, &size, NULL, 0) == 0) {
		for (size_t i = 0; i < size / sizeof(*procs); i++) {
			if (strcmp(procs[i].kp_proc.p_comm, "pdirisdec") != 0)
				continue;
			found++;
			euid = procs[i].kp_eproc.e_ucred.cr_uid;
			ruid = procs[i].kp_eproc.e_pcred.p_ruid;
		}
	}
	free(procs);
	pass = pw != NULL && found == 1 && euid == pw->pw_uid && ruid == pw->pw_uid;
	daemonResult(name, "pdirisdec's uid", pass, "%s, %d pdirisdec process(es), effective uid %u, real uid %u",
	    pw != NULL ? "_pdirisdec is in the password file" : "NO _pdirisdec account", found, euid, ruid);
}

static int
sockConnect(const char *path)
{
	struct sockaddr_un sa;
	struct timeval five = { 5, 0 };
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);

	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	strlcpy(sa.sun_path, path, sizeof(sa.sun_path));
	if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		close(fd);
		fd = -1;
	}
	// an answer that does not come is a failure, not a hang, and a connection pdirisdec closed is
	// an error on the write, not a SIGPIPE
	if (fd >= 0) {
		int one = 1;

		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &five, sizeof(five));
		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	}
	return fd;
}

// a 640x360 H.264 session on its own connection, kept open: the status pdirisdec answered, or -1000
// without an answer
static int
sockOpen(const char *path, int *fd, uint32_t *sid)
{
	pdvd_create_req_t cr = { 0x61766331u /* avc1 */, 640, 360, 0 };
	pdvd_resp_hdr_t resp;

	*sid = 0;
	if ((*fd = sockConnect(path)) < 0)
		return -1000;
	if (sockRequest(*fd, PDVD_OP_CREATE_SESSION, 0, &cr, sizeof(cr), NULL, 0) < 0 || readFull(*fd, &resp, sizeof(resp)) < 0 ||
	    resp.magic != PDVD_MAGIC)
		return -1000;
	*sid = resp.status == 0 ? resp.aux : 0;
	return resp.status;
}

static void
sockClose(int *fd, uint32_t sid)
{
	pdvd_resp_hdr_t resp;

	if (*fd >= 0 && sid != 0 && sockRequest(*fd, PDVD_OP_DESTROY_SESSION, sid, NULL, 0, NULL, 0) == 0)
		readFull(*fd, &resp, sizeof(resp));
	if (*fd >= 0)
		close(*fd);
	*fd = -1;
}

// 1 when pdirisdec answers a capabilities query on the connection
static int
sockAnswers(int fd)
{
	pdvd_resp_hdr_t resp;
	pdvd_caps_t caps;

	return fd >= 0 && sockRequest(fd, PDVD_OP_QUERY_CAPS, 0, NULL, 0, NULL, 0) == 0 && readFull(fd, &resp, sizeof(resp)) == 0 &&
	    resp.magic == PDVD_MAGIC && resp.payload_len == sizeof(caps) && readFull(fd, &caps, sizeof(caps)) == 0;
}

// L1: on the public socket one uid gets 3 of the 4 sessions. The test socket is not limited by uid,
// and the 4 across every socket still hold. A session given back can be taken again
static void
sessionLimitTest(const char *name)
{
	int fd[6] = { -1, -1, -1, -1, -1, -1 }, st[7];
	uint32_t sid[6] = { 0 };
	uint64_t info[6];

	journal("about to: %s", name);
	journalFlush();
	driverInfo(info);
	if (info[5] != 0) {
		Result *res = newResult(name, "3 sessions per uid, 4 in all");
		res->verdict = kInfo;
		snprintf(res->note, sizeof(res->note), "not run: %llu session(s) already open", info[5]);
		journal("  %s: INFO, %s", res->name, res->note);
		return;
	}
	for (int i = 0; i < 3; i++)
		st[i] = sockOpen(PDVD_SOCKET_DEFAULT, &fd[i], &sid[i]);
	st[3] = sockOpen(PDVD_SOCKET_DEFAULT, &fd[3], &sid[3]);        // the 4th of this uid: refused
	st[4] = sockOpen(TEST_SOCKET, &fd[4], &sid[4]);                // not limited by uid: the 4th in all
	st[5] = sockOpen(TEST_SOCKET, &fd[5], &sid[5]);                // the 5th in all: refused
	sockClose(&fd[3], sid[3]);
	sockClose(&fd[5], sid[5]);
	sockClose(&fd[4], sid[4]);
	sockClose(&fd[0], sid[0]);
	st[6] = sockOpen(PDVD_SOCKET_DEFAULT, &fd[0], &sid[0]);        // one given back: taken again
	for (int i = 0; i < 3; i++)
		sockClose(&fd[i], sid[i]);
	int pass = st[0] == 0 && st[1] == 0 && st[2] == 0 && st[3] == -EBUSY && st[4] == 0 && st[5] == -EBUSY && st[6] == 0;
	daemonResult(name, "3 sessions per uid, 4 in all", pass,
	    "public %d %d %d, 4th %d (want %d), test socket %d, 5th in all %d (want %d), after one closed %d", st[0], st[1], st[2], st[3],
	    -EBUSY, st[4], st[5], -EBUSY, st[6]);
}

// L2: on the public socket one uid gets 8 connections. The 9th is closed unanswered, and once they
// are closed a new one is answered again
static void
connectionLimitTest(const char *name)
{
	int fd[9], answered = 0, ninth, again = 0;

	journal("about to: %s", name);
	journalFlush();
	// pdirisdec counts a closed connection out on its own thread: L1's are gone by now
	usleep(200000);
	for (int i = 0; i < 8; i++) {
		fd[i] = sockConnect(PDVD_SOCKET_DEFAULT);
		answered += sockAnswers(fd[i]);
	}
	fd[8] = sockConnect(PDVD_SOCKET_DEFAULT);
	ninth = sockAnswers(fd[8]);
	for (int i = 0; i < 9; i++)
		if (fd[i] >= 0)
			close(fd[i]);
	// each connection's thread counts it out once it sees the close
	for (int tries = 0; tries < 20 && !again; tries++) {
		int f = sockConnect(PDVD_SOCKET_DEFAULT);

		again = sockAnswers(f);
		if (f >= 0)
			close(f);
		if (!again)
			usleep(50000);
	}
	daemonResult(name, "8 connections per uid", answered == 8 && !ninth && again,
	    "%d of 8 answered, the 9th %s, after closing them %s", answered, ninth ? "ANSWERED" : "closed unanswered",
	    again ? "answered again" : "STILL REFUSED");
}

// ---- the plan

// the same clip twice through the socket, with a pause the driver suspends the block in
static void
suspendTest(const char *name, const char *clip)
{
	uint64_t before[6], after[6];

	one(name, clip, kSocket);
	driverInfo(before);
	journal("sleeping 3 s: the driver suspends the block after 1.5 s without a session (firmware %s, %llu sessions open now)",
	    before[3] ? "running" : "not running", before[5]);
	journalFlush();
	sleep(3);
	driverInfo(after);
	journal("after 3 s: firmware %s", after[3] ? "still running: NOT suspended" : "suspended");
	Result *res = newResult(name, "idle suspend after 1.5 s");
	res->verdict = after[3] ? kFail : kPass;
	if (after[3])
		strlcpy(res->note, "the firmware was still running after 3 s without a session", sizeof(res->note));
	char second[128];
	snprintf(second, sizeof(second), "%s, again after the suspend", name);
	one(second, clip, kSocket);
}

// One session decodes a clip over and over, with a drain between passes so that each pass is a new
// hardware session on the same rings, and every frame is checked. Each frame puts at least 48 words
// into queue 1 (spec 5.4 and 5.5: a 20-word input-done and a 28-word picture message), and the
// rings keep their indices across sessions (spec 4.3.3), so minFrames correct frames prove queue 1
// wrapped minFrames * 48 / 0x40000 times or more (spec 4.3.1)
static void
soakTest(const char *name, const char *clipName, uint32_t minFrames)
{
	const PDClip *c = findClip(clipName);
	Result *res;
	Run r;

	journal("about to: %s (user client)", name);
	journalFlush();
	if (c == NULL || c->frames == 0) {
		journal("  %s: no such clip in " PDCLIP_DIR, clipName);
		res = newResult(name, clipName);
		res->verdict = kFail;
		strlcpy(res->note, "clip missing", sizeof(res->note));
		return;
	}
	uint32_t passes = (minFrames + c->frames - 1) / c->frames, total = 0, p = 0;
	uint64_t start = nowNs();

	journal("  %u passes of %u frames: queue 1 takes at least %llu words, %.1f times its 0x40000", passes, c->frames,
	    (unsigned long long)passes * c->frames * 48, passes * c->frames * 48.0 / 0x40000);
	if (openRun(&r, c, kDirect, 0) == 0) {
		for (p = 0; p < passes && !r.failed; p++) {
			r.next = r.frames = 0;
			r.drained = r.done = 0;
			r.t0 = 0;
			while (!r.done) {
				directStep(&r);
				if (!r.done && r.t0 != 0 && nowNs() - r.t0 > 10ull * 1000000000ull)
					runFail(&r, "pass %u not finished after 10 s: %u of %u access units sent, %u frames", p, r.next, c->units, r.frames);
			}
			total += r.frames;
			if (!r.failed && (r.frames != c->frames || r.badCrc + r.badPts + r.badSize != 0))
				runFail(&r, "pass %u: %u of %u frames, %u wrong crc, %u wrong pts, %u wrong size", p, r.frames, c->frames, r.badCrc,
				    r.badPts, r.badSize);
			if (p % 250 == 249)
				journal("  %u passes, %u frames correct", p + 1, total);
		}
		closeRun(&r);
	}
	double ms = (double)(nowNs() - start) / 1e6;

	res = newResult(name, c->name);
	res->frames = total;
	res->expected = passes * c->frames;
	res->ms = ms;
	res->fps = ms > 0 ? total * 1000.0 / ms : 0;
	// the same time without this tool's CRC-32, which r.crcNs sums over every pass
	double msNoCrc = ms - (double)r.crcNs / 1e6;
	res->fpsNoCrc = msNoCrc > 0 ? total * 1000.0 / msNoCrc : 0;
	res->verdict = r.failed ? kFail : kPass;
	if (r.failed)
		snprintf(res->note, sizeof(res->note), "%s", r.why);
	journal("  %s: %s, %u of %u frames in %u passes, %.1f s, %.1f frames/s, %.1f frames/s without the CRC", res->name,
	    r.failed ? "FAIL" : "PASS", total, res->expected, p, ms / 1000, res->fps, res->fpsNoCrc);
	if (r.failed) {
		journal("  the kernel's report follows");
		journalReport();
	}
	journal("done: %s: %s", name, r.failed ? "FAIL" : "PASS");
	journalFlush();
}

static void
usage(void)
{
	fprintf(stderr,
	    "usage: pdiristest                         every test, then a table\n"
	    "       pdiristest list                    the clips in " PDCLIP_DIR "\n"
	    "       pdiristest clip <name> [direct|socket|vt|cached]   one clip (default direct)\n"
	    "       pdiristest soak [<name> [<frames>]]  one session over and over, past the rings' ends\n"
	    "       pdiristest journal                 print " JOURNAL "\n");
}

// Each clip is decoded by up to three paths: direct (the user client), socket (pdirisdec's test
// socket, which takes every codec) and vt (VideoToolbox over the public socket). A test
// checks the frame count, each frame's CRC-32 and size, and presentation order and timestamps
int
main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "all";
	char when[64], why[256];
	time_t now = time(NULL);

	if (strcmp(what, "journal") == 0) {
		char buf[4096];
		ssize_t got;
		int fd = open(JOURNAL, O_RDONLY);

		if (fd < 0) {
			fprintf(stderr, "pdiristest: " JOURNAL ": %s\n", strerror(errno));
			return 2;
		}
		while ((got = read(fd, buf, sizeof(buf))) > 0)
			fwrite(buf, 1, (size_t)got, stdout);
		return 0;
	}

	DIR *dir = opendir(PDCLIP_DIR);
	struct dirent *e;
	while (dir != NULL && (e = readdir(dir)) != NULL) {
		char path[512];
		size_t len = strlen(e->d_name);

		if (len < 8 || strcmp(e->d_name + len - 7, ".pdclip") != 0 || sClipCount == kMaxClips)
			continue;
		snprintf(path, sizeof(path), PDCLIP_DIR "/%s", e->d_name);
		if (pdclip_load(&sClips[sClipCount], path, why, sizeof(why)) == 0)
			sClipCount++;
		else
			fprintf(stderr, "pdiristest: %s\n", why);
	}
	if (dir != NULL)
		closedir(dir);
	if (strcmp(what, "list") == 0) {
		for (int i = 0; i < sClipCount; i++)
			printf("%s: codec %u, %ux%u, %u access units, %u frames\n", sClips[i].name, sClips[i].codec, sClips[i].width,
			    sClips[i].height, sClips[i].units, sClips[i].frames);
		return 0;
	}
	const char *mode = argc > 3 ? argv[3] : "direct";
	if (strcmp(what, "all") != 0 && strcmp(what, "soak") != 0 && !(strcmp(what, "clip") == 0 && (argc == 3 || argc == 4) &&
	    (strcmp(mode, "direct") == 0 || strcmp(mode, "socket") == 0 || strcmp(mode, "vt") == 0 || strcmp(mode, "cached") == 0))) {
		usage();
		return 2;
	}
	if (sClipCount == 0) {
		fprintf(stderr, "pdiristest: no clips in " PDCLIP_DIR "\n");
		return 2;
	}

	mach_timebase_info(&sTimebase);
	sFrame = malloc(sFrameCap);
	sJournal = open(JOURNAL, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (sJournal < 0 || sFrame == NULL) {
		fprintf(stderr, "pdiristest: cannot open " JOURNAL " (%s): nothing is tried without the journal\n", strerror(errno));
		return 2;
	}
	strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", localtime(&now));
	journal("=== run: pdiristest %s%s%s%s%s, %s", what, argc > 2 ? " " : "", argc > 2 ? argv[2] : "", argc > 3 ? " " : "",
	    argc > 3 ? argv[3] : "", when);
	journalFlush();

	io_service_t service = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching(PDIRIS_SERVICE));
	kern_return_t kr = service != 0 ? IOServiceOpen(service, mach_task_self(), 0, &sConn) : KERN_FAILURE;
	if (kr != KERN_SUCCESS) {
		journal("cannot open the " PDIRIS_SERVICE " service (0x%x): is the kext in the collection, the video-codec node in "
		    "board.dtb, and is this root?", kr);
		journalFlush();
		return 2;
	}
	uint64_t info[6];
	driverInfo(info);
	journal("driver: codecs 0x%llx, up to %llux%llu, firmware %s, passed on hardware 0x%llx, %llu sessions open", info[0], info[1],
	    info[2], info[3] ? "running" : "not running", info[4], info[5]);
	journal("pdirisdec's test socket " TEST_SOCKET " %s", access(TEST_SOCKET, F_OK) == 0 ? "is there" : "is MISSING: is pdirisdec running?");

	if (strcmp(what, "soak") == 0) {
		long frames = argc > 3 ? strtol(argv[3], NULL, 10) : kSoakFrames;

		soakTest("W1 ring wrap soak", argc > 2 ? argv[2] : kSoakClip, frames > 0 ? (uint32_t)frames : kSoakFrames);
	} else if (strcmp(what, "clip") == 0) {
		const char *list[1] = { argv[2] };

		if (strcmp(mode, "vt") == 0)
			vtTest("one clip", argv[2]);
		else
			test("one clip", list, 1, strcmp(mode, "socket") == 0 ? kSocket : kDirect,
			    strcmp(mode, "cached") == 0 ? kPDIrisOpenCachedRead : 0, 0, 0);
	} else {
		static const char *const two[2] = { "h264_640x360_baseline", "h264_1280x720_main_b" };
		static const char *const three[3] = { "h264_1920x1080_high_b", "h264_1280x720_main_b", "h264_640x360_baseline" };
		static const char *const mid[2] = { "h264_1920x1080_high_b", "h264_640x360_baseline" };
		static const char *const c1080[1] = { "h264_1920x1080_high_b" };
		static const char *const rc[1] = { "h264_reschange_640x360_1280x720" };
		static const char *const later[4] = { "hevc_1280x720_main", "hevc_1920x1080_main", "vp9_1280x720_p0", "vp9_1920x1080_p0" };
		char name[96];

		// H.264, the advertised codec, by every path
		one("D1 user client", "h264_640x360_baseline", kDirect);
		one("D2 user client", "h264_1280x720_main_b", kDirect);
		one("D3 user client", "h264_1920x1080_high_b", kDirect);
		one("S1 pdirisdec socket", "h264_640x360_baseline", kSocket);
		one("S2 pdirisdec socket", "h264_1280x720_main_b", kSocket);
		one("S3 pdirisdec socket", "h264_1920x1080_high_b", kSocket);
		vtTest("V1 VideoToolbox", "h264_640x360_baseline");
		vtTest("V2 VideoToolbox", "h264_1280x720_main_b");
		vtTest("V3 VideoToolbox", "h264_1920x1080_high_b");
		vtTest("V4 VideoToolbox", "hevc_1280x720_main");
		vtTest("V5 VideoToolbox", "hevc_1920x1080_main");
		costTest();
		// the real path's idle suspend and resume
		suspendTest("R1 pdirisdec socket, decoded twice with a 3 s pause", "h264_640x360_baseline");
		// several sessions
		test("M1 two sessions at once", two, 2, kSocket, 0, 0, 0);
		test("M2 three sessions at once", three, 3, kDirect, 0, 0, 0);
		test("M3 a session opened and closed while another is in mid-stream", mid, 2, kDirect, 0, 10, 0);
		test("M4 cached read", c1080, 1, kDirect, kPDIrisOpenCachedRead, 0, 0);
		// HEVC and VP9, not advertised until they pass here
		for (int i = 0; i < 4; i++) {
			snprintf(name, sizeof(name), "C%d user client", 1 + i);
			one(name, later[i], kDirect);
		}
		for (int i = 0; i < 4; i++) {
			snprintf(name, sizeof(name), "C%d pdirisdec socket", 5 + i);
			one(name, later[i], kSocket);
		}
		// spec 6.7 and 6.7.1: a stream that made the firmware fail on the test equipment, let through
		// by the test-only flag, then a good clip on the restarted firmware. The first is reported, the
		// second judged
		{
			static const char *const tiny[1] = { "h264_128x128_baseline" };
			static const char *const recipe[1] = { "h264_128x128_ultrafast_g4" };
			uint64_t inf[6];

			// image 15: this one decoded 8 of 8 frames correctly and the firmware kept running (spec 14.18)
			test("F0 H.264 128x128 Baseline, the driver's own clip (INFO)", tiny, 1, kDirect, kPDIrisOpenAnySize, 0, 1);
			// encoded as the run3 stream that failed on the test equipment was
			test("F1 H.264 128x128 ultrafast, an IDR every 4, expected to make the firmware fail (spec 6.7, INFO)", recipe, 1, kDirect,
			    kPDIrisOpenAnySize, 0, 1);
			driverInfo(inf);
			journal("after F1 the firmware is %s", inf[3] ? "running: F1 did not make it fail, F2 does not exercise the restart" :
			    "not running: restarted after a failure, F2 runs on the reloaded firmware (spec 6.7.1)");
			one(inf[3] ? "F2 after F1, no restart happened" : "F2 after the firmware restart (spec 6.7.1)", "h264_640x360_baseline", kDirect);
		}
		// spec 6.7.2: 640x360 then 1280x720 in one stream, every frame at its own size
		test("X1 size change in mid-stream", rc, 1, kDirect, 0, 0, 0);
		test("X2 size change in mid-stream", rc, 1, kSocket, 0, 0, 0);
		vtTest2("X3 size change in mid-stream, parameter sets in band", rc[0], 1);
		// portrait 720x1280: over the 1088 of the short side one way up, within it the other
		one("P1 portrait, user client", "h264_720x1280_portrait", kDirect);
		one("P2 portrait, pdirisdec socket", "h264_720x1280_portrait", kSocket);
		vtTest("P3 portrait, VideoToolbox", "h264_720x1280_portrait");
		// 641x361: the last chroma row and column of an odd size, by every path
		one("O1 odd size, user client", "vp9_641x361_odd", kDirect);
		one("O2 odd size, pdirisdec socket", "vp9_641x361_odd", kSocket);
		vtTest("O3 odd size, VideoToolbox", "vp9_641x361_odd");
		// pdirisdec: the account it runs as and what one uid may hold
		userTest("U1 pdirisdec runs as _pdirisdec");
		sessionLimitTest("L1 sessions per uid on the public socket");
		connectionLimitTest("L2 connections per uid on the public socket");
		// spec 4.3.1: both rings past their ends, last because it takes the longest
		soakTest("W1 ring wrap soak", kSoakClip, kSoakFrames);
	}
	IOServiceClose(sConn);

	int failed = 0, judged = 0;
	journal("");
	journal("%-76s %-5s %-9s %9s %9s %9s", "test: clip", "", "frames", "ms", "frames/s", "no CRC");
	for (int i = 0; i < sResultCount; i++) {
		Result *r = &sResults[i];
		const char *v = r->verdict == kPass ? "PASS" : r->verdict == kInfo ? "INFO" : "FAIL";

		journal("%-76s %-5s %4u/%-4u %9.1f %9.1f %9.1f  %s", r->name, v, r->frames, r->expected, r->ms, r->fps, r->fpsNoCrc, r->note);
		if (r->verdict != kInfo)
			judged++;
		if (r->verdict == kFail)
			failed++;
	}
	journal("pdiristest: %d of %d passed%s", judged - failed, judged, failed ? ", FAILED" : "");
	journalFlush();
	return failed ? 1 : 0;
}
