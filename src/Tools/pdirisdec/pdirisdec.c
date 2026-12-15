// pdirisdec.c - the x13s's hardware video decoder (PDQcomIris) behind VideoToolbox's pdvideod socket
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <IOKit/IOKitLib.h>

#include "pdvideod_proto.h"
#include "PDQcomIrisUser.h"
#include "pdclip.h"

#define FIRMWARE "/Library/Firmware/qcom/sc8280xp/LENOVO/21BX/qcvss8280.mbn"
#define TEST_SOCKET "/var/run/pdirisdec-test.sock"
#define SELFTEST_CLIP PDCLIP_DIR "/h264_640x360_baseline.pdclip"
#define SELFTEST_LOG "/var/log/pdirisdec.log"        // the launchd job's StandardErrorPath
#define DAEMON_USER "_pdirisdec"                       // what the daemon runs as once the driver and sockets are open

enum {
	kMaxClients = 32,
	kFrameCap = 1920 * 1088 * 3 / 2 + 4096,
	kFlushMs = 10000,               // the longest a flush waits for the end of stream to come back
	kNoSpaceTries = 200,            // a decode refused for want of space, retried after fetching frames
	// frame buffers kept for reuse while sessions are open: a fresh 3 MB allocation faults in every
	// page. None are kept once the last session closes
	kSparePerSession = 6,
	kSocketBuffer = 4 << 20,        // a whole 1080p frame per socket write rather than 8 KB pieces
	// each client has its own thread. A request or answer that takes longer than this ends the
	// connection, so a client that sends half a request does not keep its sessions for good
	kClientIoMs = 5000,
	kMaxRequest = 16 << 20,         // the kernel's largest access unit (13.5 MB for VP9) and the parameter sets
	kMaxSessions = 4,               // across every client: more than the decoder's memory holds at 1080p is refused
	kMaxClientSessions = kMaxSessions,
	// one uid on the public socket cannot take every connection or every session (the test socket,
	// root only, is not limited)
	kMaxUidClients = 8,
	kMaxUidSessions = kMaxSessions - 1,
};

// what one uid holds on the public socket
typedef struct {
	uid_t uid;
	int clients, sessions;
} UidUse;

static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;      // everything below to sTimebase
static int sSessions, sClients;
static UidUse sUids[kMaxClients];

typedef struct Frame {
	struct Frame *next;
	pdvd_frame_hdr_t hdr;
	uint8_t data[];
} Frame;

typedef struct {
	int active;
	uint32_t id;
	uint64_t handle;                // the kernel's
	uint32_t codec;                 // kPDIrisCodec*
	uint8_t *extra;                 // the parameter sets VideoToolbox sent at creation, Annex B
	uint32_t extraLen;
	int needParams;                 // put extra in front of the next access unit
	int failed;
	UidUse *use;                    // counted against this uid, NULL when not limited
	Frame *head, *tail;
	uint32_t count;
	uint32_t aus, frames;
	uint64_t usDecode, usFrame, usSend;     // time in the kernel's decode and frame calls and in socket writes
	uint64_t t0, bytesOut;
} Session;

typedef struct {
	int fd;
	int test;                       // came in on the test socket
	UidUse *use;                    // the peer's uid, on the public socket
	uint32_t nextId;
	Session s[kMaxClientSessions];
} Client;

static Frame *sSpare;                   // frame buffers of kFrameCap bytes, for reuse
static uint32_t sSpareCount;
// set before the first client is served, read only after
static io_connect_t sConn;
static uint32_t sImplemented;           // PDVD_CODEC_* the driver has
static uint32_t sAdvertised;            // PDVD_CODEC_* the public socket takes
static uint32_t sMaxW = 1920, sMaxH = 1088;
static mach_timebase_info_data_t sTimebase;

static void
say(const char *fmt, ...)
{
	char line[512], when[32];
	time_t now = time(NULL);
	struct tm tm;
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	strftime(when, sizeof(when), "%H:%M:%S", localtime_r(&now, &tm));
	fprintf(stderr, "%s pdirisdec: %s\n", when, line);
}

static uint64_t
nowUs(void)
{
	return mach_absolute_time() * sTimebase.numer / sTimebase.denom / 1000;
}

static uint64_t
nowMs(void)
{
	return nowUs() / 1000;
}

static Frame *
frameGet(void)
{
	pthread_mutex_lock(&sLock);
	Frame *f = sSpare;
	if (f != NULL) {
		sSpare = f->next;
		sSpareCount--;
		f->next = NULL;
	}
	pthread_mutex_unlock(&sLock);
	return f != NULL ? f : malloc(sizeof(*f) + kFrameCap);
}

static void
framePut(Frame *f)
{
	pthread_mutex_lock(&sLock);
	if (sSpareCount < kSparePerSession * (uint32_t)sSessions) {
		f->next = sSpare;
		sSpare = f;
		sSpareCount++;
		f = NULL;
	}
	pthread_mutex_unlock(&sLock);
	free(f);
}

// sLock held: the spare frames beyond what the open sessions keep, off the list for the caller to free
static Frame *
spareTrim(void)
{
	Frame *extra = NULL;

	while (sSpareCount > kSparePerSession * (uint32_t)sSessions) {
		Frame *f = sSpare;
		sSpare = f->next;
		sSpareCount--;
		f->next = extra;
		extra = f;
	}
	return extra;
}

// sLock held: the uid's entry, made if it has none. NULL when every entry is in use
static UidUse *
uidUse(uid_t uid)
{
	UidUse *spare = NULL;

	for (int i = 0; i < kMaxClients; i++) {
		if (sUids[i].clients > 0 && sUids[i].uid == uid)
			return &sUids[i];
		if (sUids[i].clients == 0 && spare == NULL)
			spare = &sUids[i];
	}
	if (spare != NULL) {
		spare->uid = uid;
		spare->sessions = 0;
	}
	return spare;
}

static uint32_t
maskBit(uint32_t codec)
{
	return codec == kPDIrisCodecH264 ? PDVD_CODEC_H264 : codec == kPDIrisCodecHEVC ? PDVD_CODEC_HEVC :
	    codec == kPDIrisCodecVP9 ? PDVD_CODEC_VP9 : 0;
}

static uint32_t
fourccCodec(uint32_t fourcc)
{
	switch (fourcc) {
	case 0x61766331u:               // avc1
		return kPDIrisCodecH264;
	case 0x68766331u:               // hvc1
	case 0x68657631u:               // hev1
		return kPDIrisCodecHEVC;
	case 0x76703039u:               // vp09
		return kPDIrisCodecVP9;
	default:
		return 0;
	}
}

// ---- the kernel's session calls

static void
freeFrames(Session *s)
{
	for (Frame *f = s->head, *next; f != NULL; f = next) {
		next = f->next;
		framePut(f);
	}
	s->head = s->tail = NULL;
	s->count = 0;
}

// every frame the kernel has ready for the session, onto its list. 1 once the kernel says the drain
// is complete, 0 when no more are ready now, -1 on failure
static int
fetchFrames(Session *s, uint32_t waitMs)
{
	for (;;) {
		uint64_t in[2] = { s->handle, waitMs }, out[6] = { 0 };
		uint32_t outCount = 6;
		size_t size = kFrameCap;
		Frame *f = frameGet();
		if (f == NULL) {
			say("session %u: no memory for a frame", s->id);
			s->failed = 1;
			return -1;
		}
		// the kernel writes the picture straight into the buffer that goes out on the socket
		uint64_t t = nowUs();
		kern_return_t kr = IOConnectCallMethod(sConn, kPDIrisFrame, in, 2, NULL, 0, out, &outCount, f->data, &size);
		s->usFrame += nowUs() - t;

		if (kr != KERN_SUCCESS || out[0] != kPDIrisFrameReady)
			framePut(f);
		if (kr != KERN_SUCCESS) {
			say("session %u: frame call returned 0x%x after %u frames", s->id, kr, s->frames);
			s->failed = 1;
			return -1;
		}
		if (out[0] == kPDIrisFrameEnd)
			return 1;
		if (out[0] != kPDIrisFrameReady)
			return 0;
		uint32_t w = (uint32_t)out[2], h = (uint32_t)out[3], bytes = (uint32_t)out[4];
		if (bytes != pdclip_nv12_bytes(w, h) || bytes > size) {
			say("session %u: frame of %ux%u, %u bytes: not NV12", s->id, w, h, bytes);
			framePut(f);
			s->failed = 1;
			return -1;
		}
		f->next = NULL;
		f->hdr.pts = (int64_t)out[1];
		f->hdr.width = w;
		f->hdr.height = h;
		f->hdr.y_stride = w;
		f->hdr.uv_stride = (w + 1) & ~1u;
		f->hdr.data_len = bytes;
		if (s->tail != NULL)
			s->tail->next = f;
		else
			s->head = f;
		s->tail = f;
		s->count++;
		s->frames++;
		waitMs = 0;
	}
}

static int
sessionDecode(Session *s, const uint8_t *data, uint32_t len, int64_t pts)
{
	uint8_t *joined = NULL;

	if (s->failed)
		return -EIO;
	if (s->needParams && s->extraLen > 0) {
		// the stream's parameter sets in front of its first access unit, as a demuxer that keeps them
		// out of band (avcC, hvcC) leaves them. a copy that is there already does no harm
		joined = malloc((size_t)s->extraLen + len);
		if (joined == NULL)
			return -ENOMEM;
		memcpy(joined, s->extra, s->extraLen);
		memcpy(joined + s->extraLen, data, len);
		data = joined;
		len += s->extraLen;
	}

	kern_return_t kr = KERN_FAILURE;
	for (int tries = 0; tries < kNoSpaceTries; tries++) {
		uint64_t in[3] = { s->handle, (uint64_t)pts, 0 };

		uint64_t t = nowUs();
		kr = IOConnectCallMethod(sConn, kPDIrisDecode, in, 3, data, len, NULL, NULL, NULL, NULL);
		s->usDecode += nowUs() - t;
		if (kr != kIOReturnNoSpace)
			break;
		// every output buffer holds a frame not fetched: take them, then send it again
		if (fetchFrames(s, 20) < 0)
			break;
	}
	free(joined);
	if (kr == kIOReturnBadArgument) {
		// larger than the kernel takes (the parameter sets in front can push an access unit over):
		// this request is refused, the session goes on and the next access unit gets the parameter
		// sets in its place
		say("session %u: access unit %u of %u bytes refused by the driver", s->id, s->aus, len);
		return -EINVAL;
	}
	if (kr != KERN_SUCCESS) {
		say("session %u: decode call returned 0x%x at access unit %u", s->id, kr, s->aus);
		s->failed = 1;
		return -EIO;
	}
	s->needParams = 0;
	s->aus++;
	return fetchFrames(s, 0) < 0 ? -EIO : 0;
}

// the end of stream: every access unit sent so far decoded and its frame on the list. The next
// access unit starts a new stream, so it gets the parameter sets again
static int
sessionFlush(Session *s)
{
	uint64_t start = nowMs();
	uint64_t in[1] = { s->handle };
	kern_return_t kr;

	if (s->failed)
		return -EIO;
	for (;;) {
		kr = IOConnectCallMethod(sConn, kPDIrisDrain, in, 1, NULL, 0, NULL, NULL, NULL, NULL);
		if (kr != kIOReturnTimeout)
			break;
		if (fetchFrames(s, 0) < 0)
			return -EIO;
		if (nowMs() - start > kFlushMs) {
			say("session %u: the end of stream did not come back in %u ms", s->id, kFlushMs);
			s->failed = 1;
			return -ETIMEDOUT;
		}
	}
	if (kr != KERN_SUCCESS) {
		say("session %u: drain call returned 0x%x", s->id, kr);
		s->failed = 1;
		return -EIO;
	}
	for (int r = 0; r == 0;) {
		r = fetchFrames(s, 50);
		if (r < 0)
			return -EIO;
		if (r == 0 && nowMs() - start > kFlushMs) {
			say("session %u: frames still missing %u ms after the drain", s->id, kFlushMs);
			s->failed = 1;
			return -ETIMEDOUT;
		}
	}
	s->needParams = 1;
	return 0;
}

// the session's place in the counts, given back. The spare frames the remaining sessions do not keep
// are freed
static void
sessionRelease(UidUse *use)
{
	pthread_mutex_lock(&sLock);
	sSessions--;
	if (use != NULL)
		use->sessions--;
	Frame *extra = spareTrim();
	pthread_mutex_unlock(&sLock);
	while (extra != NULL) {
		Frame *next = extra->next;
		free(extra);
		extra = next;
	}
}

static void
sessionClose(Session *s)
{
	if (!s->active)
		return;
	uint64_t in[1] = { s->handle };
	IOConnectCallMethod(sConn, kPDIrisClose, in, 1, NULL, 0, NULL, NULL, NULL, NULL);
	uint64_t total = nowUs() - s->t0;
	// where the time went, to compare with the user client's own rate (pdiristest D and S tests)
	say("session %u closed: %u access units in, %u frames out%s. %llu ms open: %llu ms in decode calls, %llu ms in frame calls, "
	    "%llu ms writing %llu MB to the socket", s->id, s->aus, s->frames, s->failed ? ", failed" : "", total / 1000,
	    s->usDecode / 1000, s->usFrame / 1000, s->usSend / 1000, s->bytesOut >> 20);
	freeFrames(s);
	free(s->extra);
	sessionRelease(s->use);
	memset(s, 0, sizeof(*s));
}

// use: the uid the session counts against, NULL for the test socket and --selftest
static int
sessionOpen(Session *s, UidUse *use, uint32_t codec, uint32_t w, uint32_t h, const uint8_t *extra, uint32_t extraLen)
{
	// cached reads of the output: correct and 14 to 17 % faster than uncached ones (on the x13s)
	uint64_t in[4] = { codec, w, h, kPDIrisOpenCachedRead }, out[1] = { 0 };
	uint32_t outCount = 1;
	uint32_t lng = w > h ? w : h, shrt = w > h ? h : w;
	uint32_t maxLng = sMaxW > sMaxH ? sMaxW : sMaxH, maxShrt = sMaxW > sMaxH ? sMaxH : sMaxW;
	kern_return_t kr;
	int busy, sessions;

	memset(s, 0, sizeof(*s));
	pthread_mutex_lock(&sLock);
	sessions = sSessions;
	busy = sSessions >= kMaxSessions || (use != NULL && use->sessions >= kMaxUidSessions);
	if (!busy) {
		sSessions++;
		if (use != NULL)
			use->sessions++;
	}
	pthread_mutex_unlock(&sLock);
	if (busy) {
		say("open of a codec %u session refused: %d sessions are open%s", codec, sessions,
		    sessions < kMaxSessions ? ", the most one user has" : "");
		return -EBUSY;
	}
	if (extraLen > 0 && (s->extra = malloc(extraLen)) == NULL) {
		say("open of a codec %u session refused: no memory for %u bytes of parameter sets", codec, extraLen);
		sessionRelease(use);
		return -ENOMEM;
	}
	// the decoder's maximum is either way up, so a portrait 1080x1920 is announced as it is
	if (lng > maxLng || shrt > maxShrt)
		in[1] = in[2] = 0;      // the size the stream reports is the one that counts
	kr = IOConnectCallMethod(sConn, kPDIrisOpen, in, 4, NULL, 0, out, &outCount, NULL, NULL);
	if (kr != KERN_SUCCESS) {
		say("open of a codec %u session at %ux%u returned 0x%x", codec, w, h, kr);
		free(s->extra);
		s->extra = NULL;
		sessionRelease(use);
		return kr == kIOReturnUnsupported ? -ENOTSUP : kr == kIOReturnBusy ? -EBUSY : -EIO;
	}
	if (extraLen > 0) {
		memcpy(s->extra, extra, extraLen);
		s->extraLen = extraLen;
	}
	s->use = use;
	s->handle = out[0];
	s->t0 = nowUs();
	s->codec = codec;
	s->needParams = 1;
	s->active = 1;
	return 0;
}

// ---- the socket protocol

// a socket call that timed out (SO_RCVTIMEO, SO_SNDTIMEO) is tried again until kClientIoMs from start
static int
again(uint64_t start)
{
	return errno == EINTR || ((errno == EAGAIN || errno == EWOULDBLOCK) && nowMs() - start < kClientIoMs);
}

static int
readFull(int fd, void *buf, size_t n)
{
	uint8_t *p = buf;
	uint64_t start = nowMs();

	while (n > 0) {
		ssize_t r = read(fd, p, n);
		if (r < 0 && again(start))
			continue;
		if (r <= 0)
			return -1;
		p += r;
		n -= (size_t)r;
	}
	return 0;
}

static int
writeFull(int fd, const void *buf, size_t n)
{
	const uint8_t *p = buf;
	uint64_t start = nowMs();

	while (n > 0) {
		ssize_t w = write(fd, p, n);
		if (w < 0 && again(start))
			continue;
		if (w <= 0)
			return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

static int
writevFull(int fd, struct iovec *iov, int n)
{
	uint64_t start = nowMs();

	while (n > 0) {
		ssize_t w = writev(fd, iov, n);
		if (w < 0 && again(start))
			continue;
		if (w <= 0)
			return -1;
		while (n > 0 && (size_t)w >= iov->iov_len) {
			w -= (ssize_t)iov->iov_len;
			iov++;
			n--;
		}
		if (n > 0) {
			iov->iov_base = (uint8_t *)iov->iov_base + w;
			iov->iov_len -= (size_t)w;
		}
	}
	return 0;
}

static int
sendResp(int fd, int32_t status, uint32_t aux, const void *payload, uint32_t len)
{
	pdvd_resp_hdr_t h = { PDVD_MAGIC, status, aux, len };

	if (writeFull(fd, &h, sizeof(h)) < 0)
		return -1;
	return len > 0 ? writeFull(fd, payload, len) : 0;
}

static int
sendFrames(int fd, Session *s, int32_t status)
{
	uint64_t total = 0;

	for (Frame *f = s->head; f != NULL; f = f->next)
		total += sizeof(f->hdr) + f->hdr.data_len;
	if (total > PDVD_MAX_PAYLOAD) {
		freeFrames(s);
		return sendResp(fd, -E2BIG, 0, NULL, 0);
	}
	pdvd_resp_hdr_t h = { PDVD_MAGIC, status, s->count, (uint32_t)total };
	uint64_t t = nowUs();
	int rc = writeFull(fd, &h, sizeof(h));
	for (Frame *f = s->head; rc == 0 && f != NULL; f = f->next) {
		struct iovec iov[2] = { { &f->hdr, sizeof(f->hdr) }, { f->data, f->hdr.data_len } };
		rc = writevFull(fd, iov, 2);
	}
	s->usSend += nowUs() - t;
	s->bytesOut += total;
	freeFrames(s);
	return rc;
}

static void
clientClose(Client *c)
{
	for (int i = 0; i < kMaxClientSessions; i++)
		sessionClose(&c->s[i]);
	close(c->fd);
	pthread_mutex_lock(&sLock);
	sClients--;
	if (c->use != NULL)
		c->use->clients--;
	pthread_mutex_unlock(&sLock);
	free(c);
}

static int
handleRequest(Client *c)
{
	pdvd_req_hdr_t req;
	uint8_t *payload = NULL;
	int rc;

	if (readFull(c->fd, &req, sizeof(req)) < 0)
		return -1;
	if (req.magic != PDVD_MAGIC || req.payload_len > kMaxRequest) {
		sendResp(c->fd, -EINVAL, 0, NULL, 0);
		return -1;
	}
	if (req.payload_len > 0 && ((payload = malloc(req.payload_len)) == NULL || readFull(c->fd, payload, req.payload_len) < 0)) {
		free(payload);
		return -1;
	}

	uint32_t allowed = c->test ? sImplemented : sAdvertised;
	if (req.op == PDVD_OP_QUERY_CAPS) {
		pdvd_caps_t caps;

		memset(&caps, 0, sizeof(caps));
		caps.codec_mask = allowed;
		// either way up: a portrait 1080x1920 decodes too
		caps.max_width = sMaxW;
		caps.max_height = sMaxH;
		caps.version = PDVD_VERSION;
		strlcpy(caps.device_name, "Qualcomm Iris video (PDQcomIris)", sizeof(caps.device_name));
		rc = sendResp(c->fd, 0, caps.codec_mask, &caps, sizeof(caps));
	} else if (req.op == PDVD_OP_CREATE_SESSION) {
		pdvd_create_req_t cr;
		Session *s = NULL;
		uint32_t codec;

		for (int i = 0; i < kMaxClientSessions && s == NULL; i++)
			if (!c->s[i].active)
				s = &c->s[i];
		if (req.payload_len < sizeof(cr)) {
			rc = sendResp(c->fd, -EINVAL, 0, NULL, 0);
		} else if (memcpy(&cr, payload, sizeof(cr)), cr.extradata_len > req.payload_len - sizeof(cr)) {
			rc = sendResp(c->fd, -EINVAL, 0, NULL, 0);
		} else if ((codec = fourccCodec(cr.fourcc)) == 0 || (maskBit(codec) & allowed) == 0) {
			rc = sendResp(c->fd, -ENOTSUP, 0, NULL, 0);
		} else if (s == NULL) {
			rc = sendResp(c->fd, -ENOMEM, 0, NULL, 0);
		} else {
			int err = sessionOpen(s, c->use, codec, cr.width, cr.height, payload + sizeof(cr), cr.extradata_len);

			if (err < 0) {
				rc = sendResp(c->fd, err, 0, NULL, 0);
			} else {
				s->id = ++c->nextId;
				say("session %u: codec %u, %ux%u announced, %u bytes of parameter sets%s", s->id, codec, cr.width,
				    cr.height, cr.extradata_len, c->test ? ", test socket" : "");
				rc = sendResp(c->fd, 0, s->id, NULL, 0);
			}
		}
	} else {
		Session *s = NULL;

		for (int i = 0; i < kMaxClientSessions && s == NULL; i++)
			if (c->s[i].active && c->s[i].id == req.session_id)
				s = &c->s[i];
		if (s == NULL) {
			rc = sendResp(c->fd, -ENOENT, 0, NULL, 0);
		} else if (req.op == PDVD_OP_DECODE) {
			pdvd_decode_req_t dr;

			if (req.payload_len < sizeof(dr)) {
				rc = sendResp(c->fd, -EINVAL, 0, NULL, 0);
			} else if (memcpy(&dr, payload, sizeof(dr)), dr.data_len > req.payload_len - sizeof(dr)) {
				rc = sendResp(c->fd, -EINVAL, 0, NULL, 0);
			} else {
				int err = dr.data_len > 0 ? sessionDecode(s, payload + sizeof(dr), dr.data_len, dr.pts) : 0;

				if (err == 0 && (dr.flags & PDVD_FLAG_EOS) != 0)
					err = sessionFlush(s);
				rc = sendFrames(c->fd, s, err);
			}
		} else if (req.op == PDVD_OP_FLUSH) {
			rc = sendFrames(c->fd, s, sessionFlush(s));
		} else if (req.op == PDVD_OP_DESTROY_SESSION) {
			sessionClose(s);
			rc = sendResp(c->fd, 0, 0, NULL, 0);
		} else {
			rc = sendResp(c->fd, -ENOSYS, 0, NULL, 0);
		}
	}
	free(payload);
	return rc;
}

static int
listenOn(const char *path, mode_t mode)
{
	struct sockaddr_un sa;
	int fd;

	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	if (strlen(path) >= sizeof(sa.sun_path))
		return -1;
	strlcpy(sa.sun_path, path, sizeof(sa.sun_path));
	unlink(path);
	if ((fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return -1;
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0 || chmod(path, mode) < 0 || listen(fd, 16) < 0) {
		say("%s: %s", path, strerror(errno));
		close(fd);
		return -1;
	}
	return fd;
}

// one client's requests, on its own thread: a client that is slow to send or to read holds up only
// itself. The kernel calls of every client go through the one connection, and the kernel caps any
// wait inside one at 100 ms
static void *
clientThread(void *arg)
{
	Client *c = arg;

	for (;;) {
		// between requests a client may stay quiet as long as it likes
		struct pollfd p = { c->fd, POLLIN, 0 };
		if (poll(&p, 1, -1) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (handleRequest(c) < 0)
			break;
	}
	clientClose(c);
	return NULL;
}

static void
clientStart(int fd, int test)
{
	uid_t uid = 0;
	gid_t gid = 0;
	UidUse *use = NULL;
	Client *c = calloc(1, sizeof(*c));
	const char *why = NULL;

	if (c == NULL || getpeereid(fd, &uid, &gid) < 0) {
		free(c);
		close(fd);
		return;
	}
	pthread_mutex_lock(&sLock);
	if (sClients >= kMaxClients)
		why = "connections are open";
	else if (!test && ((use = uidUse(uid)) == NULL || use->clients >= kMaxUidClients))
		why = "connections are open for its uid";
	if (why == NULL) {
		sClients++;
		if (use != NULL)
			use->clients++;
	}
	pthread_mutex_unlock(&sLock);
	if (why != NULL) {
		say("connection from uid %u refused: the most %s", uid, why);
		free(c);
		close(fd);
		return;
	}

	int buf = kSocketBuffer;
	struct timeval tick = { 1, 0 };
	setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf, sizeof(buf));
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tick, sizeof(tick));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tick, sizeof(tick));
	c->fd = fd;
	c->test = test;
	c->use = use;

	pthread_attr_t attr;
	pthread_t thread;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&thread, &attr, clientThread, c) != 0) {
		say("connection from uid %u dropped: no thread for it", uid);
		clientClose(c);
	}
	pthread_attr_destroy(&attr);
}

// root is needed only to open the driver and bind the sockets, both done by now
static int
dropPrivileges(void)
{
	struct passwd *pw = getpwnam(DAEMON_USER);
	const char *name = DAEMON_USER;

	if (pw == NULL) {
		say("no " DAEMON_USER " account: running as nobody");
		pw = getpwnam("nobody");
		name = "nobody";
	}
	if (pw == NULL) {
		say("no " DAEMON_USER " or nobody account");
		return -1;
	}
	gid_t gid = pw->pw_gid;
	uid_t uid = pw->pw_uid;
	if (setgroups(1, &gid) < 0 || setgid(gid) < 0 || setuid(uid) < 0) {
		say("cannot become %s: %s", name, strerror(errno));
		return -1;
	}
	if (setuid(0) == 0) {
		say("still able to become root after becoming %s", name);
		return -1;
	}
	return 0;
}

static int
runDaemon(const char *path, const char *testPath)
{
	struct pollfd pfd[2];
	int srv[2];

	signal(SIGPIPE, SIG_IGN);
	srv[0] = listenOn(path, 0666);
	srv[1] = listenOn(testPath, 0600);
	if (srv[0] < 0 || srv[1] < 0 || dropPrivileges() < 0)
		return 1;
	say("listening on %s (codecs 0x%x) and %s (codecs 0x%x), up to %ux%u either way up", path, sAdvertised, testPath,
	    sImplemented, sMaxW, sMaxH);
	for (;;) {
		for (int k = 0; k < 2; k++) {
			pfd[k].fd = srv[k];
			pfd[k].events = POLLIN;
			pfd[k].revents = 0;
		}
		if (poll(pfd, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			say("poll: %s", strerror(errno));
			return 1;
		}
		for (int k = 0; k < 2; k++) {
			if ((pfd[k].revents & POLLIN) == 0)
				continue;
			int fd = accept(srv[k], NULL, NULL);
			if (fd >= 0)
				clientStart(fd, k == 1);
		}
	}
}

// ---- start

static void
serviceArrived(void *refcon, io_iterator_t it)
{
	(void)refcon;
	(void)it;
}

// the PDQcomIris service, once it is there: the kext may come up any time after launchd starts this
static io_service_t
waitForService(void)
{
	IONotificationPortRef port = IONotificationPortCreate(kIOMasterPortDefault);
	io_iterator_t it = 0;
	io_service_t service = 0;

	if (port == NULL || IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, IOServiceMatching(PDIRIS_SERVICE),
	    serviceArrived, NULL, &it) != KERN_SUCCESS) {
		if (port != NULL)
			IONotificationPortDestroy(port);
		return IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching(PDIRIS_SERVICE));
	}
	for (int said = 0; (service = IOIteratorNext(it)) == 0; said = 1) {
		struct {
			mach_msg_header_t h;
			uint8_t body[1024];
		} msg;

		if (!said)
			say("waiting for the " PDIRIS_SERVICE " service");
		// the notification's message only wakes this up: the iterator says what arrived
		mach_msg(&msg.h, MACH_RCV_MSG, 0, sizeof(msg), IONotificationPortGetMachPort(port), MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
	}
	IOObjectRelease(it);
	IONotificationPortDestroy(port);
	return service;
}

// 0 with the user client open, 1 when there is nothing to drive (no firmware, no service), 2 on error
static int
openDriver(int wait)
{
	io_service_t service;
	struct stat st;

	if (stat(FIRMWARE, &st) != 0) {
		say("no firmware at " FIRMWARE ": nothing to do");
		return 1;
	}
	if (wait)
		service = waitForService();
	else
		service = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching(PDIRIS_SERVICE));
	if (service == 0) {
		say("no " PDIRIS_SERVICE " service: nothing to do");
		return 1;
	}
	kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0, &sConn);
	IOObjectRelease(service);
	if (kr != KERN_SUCCESS) {
		say("cannot open " PDIRIS_SERVICE " (0x%x)", kr);
		return 2;
	}
	uint64_t info[6] = { 0 };
	uint32_t n = 6;
	if (IOConnectCallMethod(sConn, kPDIrisInfo, NULL, 0, NULL, 0, info, &n, NULL, NULL) == KERN_SUCCESS) {
		for (uint32_t c = kPDIrisCodecH264; c <= kPDIrisCodecVP9; c++)
			if ((info[0] & (1u << c)) != 0)
				sImplemented |= maskBit(c);
		sMaxW = (uint32_t)info[1];
		sMaxH = (uint32_t)info[2];
	}
	if (sImplemented == 0)
		sImplemented = PDVD_CODEC_H264;
	return 0;
}

static int
selfTest(const char *path)
{
	PDClip c;
	char why[256];
	Session s;
	uint32_t got = 0, bad = 0;
	uint64_t t0;

	if (pdclip_load(&c, path, why, sizeof(why)) != 0) {
		printf("pdirisdec: %s\n", why);
		return 1;
	}
	if (sessionOpen(&s, NULL, c.codec, c.width, c.height, NULL, 0) != 0) {
		printf("pdirisdec: could not open a session: FAIL\n");
		return 1;
	}
	s.id = 1;
	t0 = nowMs();
	int err = 0;
	for (uint32_t i = 0; i < c.units && err == 0; i++)
		err = sessionDecode(&s, c.unit[i], c.unitLen[i], c.unitPts[i]);
	if (err == 0)
		err = sessionFlush(&s);
	uint64_t ms = nowMs() - t0;
	for (Frame *f = s.head; f != NULL; f = f->next, got++) {
		uint32_t crc = pdclip_crc32(0, f->data, f->hdr.data_len);
		int ok = got < c.frames && crc == c.frameCrc[got] && f->hdr.pts == c.framePts[got] && f->hdr.width == c.frameW[got] &&
		    f->hdr.height == c.frameH[got];

		if (!ok) {
			bad++;
			printf("pdirisdec: frame %u: %ux%u pts %lld crc32 %08x, expected %ux%u pts %lld crc32 %08x\n", got, f->hdr.width,
			    f->hdr.height, (long long)f->hdr.pts, crc, got < c.frames ? c.frameW[got] : 0, got < c.frames ? c.frameH[got] : 0,
			    (long long)(got < c.frames ? c.framePts[got] : 0), got < c.frames ? c.frameCrc[got] : 0);
		}
	}
	sessionClose(&s);
	int pass = err == 0 && bad == 0 && got == c.frames;
	printf("pdirisdec: %s: %u of %u frames, %u wrong, %llu ms%s -> %s\n", c.name, got, c.frames, bad, (unsigned long long)ms,
	    err != 0 ? ", the decode failed" : "", pass ? "PASS" : "FAIL");
	// the verdict also goes to the daemon's log, which is what comes back from the machine
	FILE *log = fopen(SELFTEST_LOG, "a");
	if (log != NULL) {
		char when[32];
		time_t now = time(NULL);

		strftime(when, sizeof(when), "%H:%M:%S", localtime(&now));
		fprintf(log, "%s pdirisdec --selftest: %s: %u of %u frames, %u wrong, %llu ms%s -> %s\n", when, c.name, got, c.frames, bad,
		    (unsigned long long)ms, err != 0 ? ", the decode failed" : "", pass ? "PASS" : "FAIL");
		fclose(log);
	}
	pdclip_free(&c);
	return pass ? 0 : 1;
}

static uint32_t
parseCodecs(const char *list)
{
	uint32_t mask = 0;
	char buf[128], *save = NULL;

	strlcpy(buf, list, sizeof(buf));
	for (char *t = strtok_r(buf, ",", &save); t != NULL; t = strtok_r(NULL, ",", &save)) {
		if (strcmp(t, "h264") == 0)
			mask |= PDVD_CODEC_H264;
		else if (strcmp(t, "hevc") == 0)
			mask |= PDVD_CODEC_HEVC;
		else if (strcmp(t, "vp9") == 0)
			mask |= PDVD_CODEC_VP9;
		else if (strcmp(t, "all") == 0)
			mask |= PDVD_CODEC_H264 | PDVD_CODEC_HEVC | PDVD_CODEC_VP9;
	}
	return mask;
}

// Two sockets. The public one (PDVD_SOCKET_DEFAULT) advertises the codecs that have decoded
// correctly on the hardware, or what --codecs names, and VideoToolbox falls back to its other
// decoders for the rest. The test socket (root only) takes every codec the driver has, for
// pdiristest. Without the firmware the daemon exits 0 and launchd leaves it down, with it the daemon
// waits for the PDQcomIris service however long it takes. Once the driver and the sockets are open it
// runs as _pdirisdec. --selftest decodes the 640x360 H.264 clip and checks every frame's CRC-32
int
main(int argc, char **argv)
{
	const char *path = PDVD_SOCKET_DEFAULT, *testPath = TEST_SOCKET, *clip = SELFTEST_CLIP;
	int daemon = 0, selftest = 0;
	// all three passed on the x13s through the user client and the socket
	uint32_t want = PDVD_CODEC_H264 | PDVD_CODEC_HEVC | PDVD_CODEC_VP9;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IOLBF, 0);
	mach_timebase_info(&sTimebase);
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--daemon") == 0) {
			daemon = 1;
			if (i + 1 < argc && argv[i + 1][0] != '-')
				path = argv[++i];
		} else if (strcmp(argv[i], "--test-socket") == 0 && i + 1 < argc) {
			testPath = argv[++i];
		} else if (strcmp(argv[i], "--codecs") == 0 && i + 1 < argc) {
			want = parseCodecs(argv[++i]);
		} else if (strcmp(argv[i], "--selftest") == 0) {
			selftest = 1;
			if (i + 1 < argc && argv[i + 1][0] != '-')
				clip = argv[++i];
		} else {
			fprintf(stderr, "usage: pdirisdec --daemon [socket] [--test-socket path] [--codecs h264,hevc,vp9]\n"
			    "       pdirisdec --selftest [clip.pdclip]\n");
			return 2;
		}
	}
	if (!daemon && !selftest)
		selftest = 1;

	int rc = openDriver(daemon);
	if (rc != 0)
		return rc == 1 ? (daemon ? 0 : 1) : 2;
	sAdvertised = want & sImplemented;
	if (selftest)
		return selfTest(clip);
	return runDaemon(path, testPath);
}
