// PDControlVaultShared.h - the user client of a ControlVault fingerprint device, shared with cvfpd
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// IOServiceOpen on a PDControlVault service, by root holding the entitlement below, one client at a time.
// - kPDCVMethodSend takes one whole command frame as its structure input and writes it to bulk out.
//   The kext checks the frame's header and refuses commands that are not on its list.
// - What the device sends arrives in the shared IODataQueue of memory type 0 (IOConnectMapMemory64),
//   each entry a struct pdcv_entry and its data. The data-available message goes to the port set
//   with IOConnectSetNotificationPort (type 0).
#ifndef PD_CONTROLVAULT_SHARED_H
#define PD_CONTROLVAULT_SHARED_H

#include <stdint.h>

#define kPDControlVaultClass "PDControlVault"
#define kPDControlVaultEntitlement "org.puredarwin.controlvault.device"

// the largest frame either way: no command this driver allows comes near it
#define PDCV_MAX_FRAME 16384

enum {
	kPDCVMethodSend,        // struct in: one frame
	kPDCVMethodCount
};

enum {
	PDCV_ENTRY_FRAME = 1,   // data: a reply frame read from bulk in
	PDCV_ENTRY_EVENT = 2,   // data: the 8-byte packet of an event other than reply-ready
	PDCV_ENTRY_DROPPED = 3, // no data: a frame was announced but could not be read or was too large
	PDCV_ENTRY_GONE = 4,    // no data: the device is gone, nothing follows
	PDCV_ENTRY_OVERFLOW = 5, // no data: the queue was full, entries were lost, nothing follows
};

struct pdcv_entry {
	uint32_t kind;
	uint32_t len;           // bytes of data after this header
};

// Whether a frame may go to the device: a whole 44-byte header that matches the frame's size, a host
// request or callback answer, and a command fingerprint work needs. Session (0x02, 0x04, 0x07,
// 0x23, 0x24), version (0x39), enroll (0x20) and verify (0x21). Firmware update, reboot, image
// capture and everything else are refused.
static inline int
pdcv_frame_allowed(const uint8_t *f, uint32_t n)
{
	uint32_t type, len;
	uint16_t cmd, flags;

	if (n < 44 || n > PDCV_MAX_FRAME)
		return 0;
	type = (uint32_t)f[0] | (uint32_t)f[1] << 8 | (uint32_t)f[2] << 16 | (uint32_t)f[3] << 24;
	len = (uint32_t)f[4] | (uint32_t)f[5] << 8 | (uint32_t)f[6] << 16 | (uint32_t)f[7] << 24;
	cmd = (uint16_t)(f[8] | f[9] << 8);
	flags = (uint16_t)(f[10] | f[11] << 8);
	if (type != 1 || len != n || f[12] != 2 || f[13] != 0)
		return 0;
	// message type 0 is a request, 3 a callback answer
	if (((flags >> 7) & 3) != 0 && ((flags >> 7) & 3) != 3)
		return 0;
	switch (cmd) {
	case 0x02: case 0x04: case 0x07: case 0x20: case 0x21: case 0x23: case 0x24: case 0x39:
		return 1;
	}
	return 0;
}

#endif
