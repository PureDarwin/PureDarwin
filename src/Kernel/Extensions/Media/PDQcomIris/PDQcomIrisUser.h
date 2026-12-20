// PDQcomIrisUser.h - the user client interface of PDQcomIris, shared by the kext and its clients
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDQCOMIRISUSER_H
#define PDQCOMIRISUSER_H

#include <stdint.h>

#define PDIRIS_SERVICE "PDQcomIris"

enum {
	kPDIrisCodecH264 = 1,
	kPDIrisCodecHEVC = 2,
	kPDIrisCodecVP9 = 3,
};

// Open with IOServiceOpen on PDIRIS_SERVICE, as root. Any number of connections, each with any
// number of sessions. One call at a time touches the hardware, so the sessions take turns. A call
// waits at most 100 ms for a decoded frame or for the end of stream, but any call can take seconds
// when it has to do more than wait: start the firmware (kPDIrisOpen), answer the stream's size or a
// change of it (kPDIrisDecode and kPDIrisFrame), finish a hardware session after its end of stream,
// or restart the firmware after a failure. Each firmware answer is waited for up to 2 s, and
// kPDIrisClose drains for up to 6 s before it closes. Every other session waits meanwhile


// IOConnectCallMethod selectors
enum {
	// scalar in: codec, width, height, flags. scalar out: the session's handle.
	// Width and height are the stream's announced size and may be 0. the size that counts is the
	// one the stream itself reports. kIOReturnNotReady: the firmware did not come up
	kPDIrisOpen = 0,
	// scalar in: handle, pts, flags (0). struct in: one access unit (Annex B for H.264 and HEVC, one
	// frame for VP9). The pts comes back with the frame decoded from this access unit.
	// kIOReturnNoSpace: fetch frames first, then send it again
	kPDIrisDecode = 1,
	// scalar in: handle, milliseconds to wait for a frame (at most 100 are waited). struct out: the
	// NV12 picture, width x height luma bytes, then width x height/2 interleaved CbCr bytes, no
	// padding. scalar out: status (kPDIrisFrame*), pts, width, height, bytes, frames fetched so far
	kPDIrisFrame = 2,
	// scalar in: handle. Every access unit sent so far is decoded and its frame made ready.
	// kIOReturnTimeout: not yet. fetch frames and call again. After success fetch frames until
	// kPDIrisFrameEnd. The next access unit must then start a new sequence
	kPDIrisDrain = 3,
	// scalar in: handle. The session ends. frames not fetched are gone
	kPDIrisClose = 4,
	// scalar out: codecs implemented (bit per kPDIrisCodec*), maximum width, maximum height,
	// 1 if the firmware runs, codecs that have passed on hardware, sessions open now
	kPDIrisInfo = 5,
	kPDIrisMethodCount
};

enum {
	kPDIrisOpenCachedRead = 1u << 0,        // read output frames through the cpu cache
	// tests only: H.264 and HEVC below 320x240 are not refused. On the test equipment such streams end
	// in a firmware failure (spec 6.7). pdiristest uses it to exercise the restart of spec 6.7.1
	kPDIrisOpenAnySize = 1u << 1,
};

enum {
	kPDIrisFrameReady = 0,                  // a frame is in the output structure
	kPDIrisFrameNone = 1,                   // none ready yet
	kPDIrisFrameEnd = 2,                    // none, and none will come: the drain is complete
};

// the largest picture a session accepts, either way up (kPDIrisInfo reports the same)
enum {
	kPDIrisMaxLong = 1920,
	kPDIrisMaxShort = 1088,
};

#endif
