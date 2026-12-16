// PDQcomUCSI.cpp - usb-c connector state over ucsi and glink for the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The commands and the data block follow the USB Type-C Connector System Software Interface
// specification 1.2. The glink framing and the bit meanings that the specification leaves to the
// platform follow the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>

#include "PDQcomUCSI.h"
#include "PDQcomGlink.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomUCSI, IOService);

enum {
	kOwnerUcsi = 0x800b,
	kTypeRequest = 1,
	kTypeNotify = 2,
	kOpRead = 0x11,
	kOpWrite = 0x12,
	kOpNotify = 0x13,
	kHeaderLen = 12,
	kRequestMs = 1000,

	kCciCmdDone = 1u << 31,
	kCciError = 1u << 30,
	kCciAckDone = 1u << 29,
	kCciNotSupported = 1u << 25,

	kCmdAck = 0x04,
	kCmdSetNotify = 0x05,
	kCmdGetCapability = 0x06,
	kCmdGetConnectorStatus = 0x12,
	kAckConnector = 1,
	kAckCommand = 2,
	kNotifyInit = 0x8001,
	kNotifyAll = 0xdb05,

};

static const char kChannel[] = "PMIC_RTR_ADSP_APPS";
static const char *const kOpModes[] = { "none", "usb", "bc", "pd", "typec-1.5a", "typec-3a", "unknown", "unknown" };

static inline uint32_t
word(const uint8_t *p, uint32_t off)
{
	return (uint32_t)p[off] | ((uint32_t)p[off + 1] << 8) | ((uint32_t)p[off + 2] << 16) | ((uint32_t)p[off + 3] << 24);
}

static bool
compatHas(OSData *compat, const char *want)
{
	const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

	for (size_t off = 0; c != NULL && off < compat->getLength(); off += strlen(c + off) + 1) {
		if (strcmp(c + off, want) == 0)
			return true;
	}
	return false;
}

// Runs on the glink poll thread, so it only copies and sets flags.
void
PDQcomUCSI::receive(const uint8_t *data, uint32_t len)
{
	uint32_t type, op;

	if (len < kHeaderLen || word(data, 0) != kOwnerUcsi)
		return;
	type = word(data, 4);
	op = word(data, 8);

	IOLockLock(fLock);
	if (type == kTypeRequest && fExpecting && op == fExpectOp) {
		if (op == kOpRead) {
			uint32_t n = len - kHeaderLen < kBlockLen ? len - kHeaderLen : kBlockLen;

			bzero(fBlock, sizeof(fBlock));
			memcpy(fBlock, data + kHeaderLen, n);
		}
		fRespReady = true;
		fExpecting = false;
	} else if (type == kTypeNotify && op == kOpNotify && len >= kHeaderLen + 4) {
		uint32_t conn;

		fCci = word(data, kHeaderLen);
		fCciSeq++;
		conn = (fCci >> 1) & 0x7f;
		if (conn != 0 && conn < 32)
			fChanged |= 1u << conn;
	}
	IOLockUnlock(fLock);
}

static void
receiveEntry(void *ctx, const uint8_t *data, uint32_t len)
{
	static_cast<PDQcomUCSI *>(ctx)->receive(data, len);
}

bool
PDQcomUCSI::request(uint32_t op, const void *payload, uint32_t plen)
{
	uint8_t msg[kHeaderLen + kBlockLen];
	uint32_t hdr[3] = { kOwnerUcsi, kTypeRequest, op };
	bool ok = false;

	if (plen > kBlockLen)
		return false;
	memcpy(msg, hdr, sizeof(hdr));
	if (plen != 0)
		memcpy(msg + kHeaderLen, payload, plen);

	IOLockLock(fLock);
	fRespReady = false;
	fExpecting = true;
	fExpectOp = op;
	IOLockUnlock(fLock);

	if (fGlink->send(fHandle, msg, kHeaderLen + plen) == kIOReturnSuccess) {
		for (uint32_t waited = 0; waited < kRequestMs && !ok; waited += 5) {
			IOSleep(5);
			IOLockLock(fLock);
			ok = fRespReady;
			IOLockUnlock(fLock);
		}
	}
	IOLockLock(fLock);
	fExpecting = false;
	IOLockUnlock(fLock);
	return ok;
}

// version u16 at 0, CCI u32 at 4, CONTROL u64 at 8, MESSAGE_IN at 16
bool
PDQcomUCSI::readBlock(uint32_t *cci, uint8_t *msgIn)
{
	if (!request(kOpRead, NULL, 0))
		return false;
	IOLockLock(fLock);
	if (cci != NULL)
		*cci = word(fBlock, 4);
	if (msgIn != NULL)
		memcpy(msgIn, fBlock + 16, kMsgInLen);
	IOLockUnlock(fLock);
	return true;
}

// An error ends any wait. A command that returns data ends on a CCI with a data length,
// because the PPM also sends a bare command-complete CCI on its own.
static bool
cciHit(uint32_t cci, uint32_t bits, bool needData)
{
	if (cci & (kCciError | kCciNotSupported))
		return true;
	return (cci & bits) != 0 && (!needData || ((cci >> 8) & 0xff) != 0);
}

// waits for a notification after seq, and reads the block when none comes
bool
PDQcomUCSI::waitCci(uint32_t seq, uint32_t bits, bool needData, uint32_t *cci)
{
	for (uint32_t waited = 0; waited < kRequestMs; waited += 5) {
		IOLockLock(fLock);
		bool hit = fCciSeq != seq && cciHit(fCci, bits, needData);
		uint32_t v = fCci;
		IOLockUnlock(fLock);

		if (hit) {
			*cci = v;
			return true;
		}
		if (waited != 0 && waited % 100 == 0 && readBlock(&v, NULL) && cciHit(v, bits, needData)) {
			*cci = v;
			return true;
		}
		IOSleep(5);
	}
	return false;
}

bool
PDQcomUCSI::command(uint64_t control, uint8_t *msgIn, uint8_t ack)
{
	uint8_t block[kBlockLen] = { 0 };
	uint32_t seq, cci = 0, ackCci;
	uint64_t ackControl = kCmdAck | ((uint64_t)ack << 16);
	bool ok;

	memcpy(block + 8, &control, sizeof(control));
	IOLockLock(fLock);
	seq = fCciSeq;
	IOLockUnlock(fLock);
	if (!request(kOpWrite, block, sizeof(block)) || !waitCci(seq, kCciCmdDone, msgIn != NULL, &cci)) {
		IOLog("PDQcomUCSI: command 0x%02x got no answer\n", (unsigned)(control & 0xff));
		return false;
	}
	fLastCci = cci;
	ok = (cci & (kCciError | kCciNotSupported)) == 0;
	if (ok && msgIn != NULL)
		ok = readBlock(NULL, msgIn);

	memcpy(block + 8, &ackControl, sizeof(ackControl));
	IOLockLock(fLock);
	seq = fCciSeq;
	IOLockUnlock(fLock);
	if (!request(kOpWrite, block, sizeof(block)) || !waitCci(seq, kCciAckDone, false, &ackCci))
		IOLog("PDQcomUCSI: ack after command 0x%02x got no answer\n", (unsigned)(control & 0xff));
	if (!ok)
		IOLog("PDQcomUCSI: command 0x%02x failed, cci 0x%08x\n", (unsigned)(control & 0xff), cci);
	return ok;
}

// GET_CONNECTOR_STATUS byte 2: op mode in bits 2:0, connected in bit 3, bit 4 set when this side
// gives power. byte 3 bits 7:5 are the partner type. bytes 4-7 hold the PD request data object.
void
PDQcomUCSI::updateConnector(unsigned conn, uint8_t ack)
{
	uint8_t msg[kMsgInLen];
	OSDictionary *port;
	OSArray *ports;

	if (!command(kCmdGetConnectorStatus | ((uint64_t)conn << 16), msg, ack))
		return;

	bool connected = (msg[2] & 0x08) != 0;
	bool source = (msg[2] & 0x10) != 0;
	unsigned mode = msg[2] & 0x7;
	uint32_t rdo = word(msg, 4);

	if ((port = OSDictionary::withCapacity(8)) == NULL)
		return;
	OSNumber *n = OSNumber::withNumber(conn, 32);
	port->setObject("Connector", n);
	OSSafeReleaseNULL(n);
	port->setObject("Connected", connected ? kOSBooleanTrue : kOSBooleanFalse);
	if (connected) {
		const OSSymbol *s;

		if ((s = OSSymbol::withCString(source ? "source" : "sink")) != NULL) {
			port->setObject("PowerRole", s);
			s->release();
		}
		if ((s = OSSymbol::withCString(kOpModes[mode])) != NULL) {
			port->setObject("PowerOpMode", s);
			s->release();
		}
		if ((n = OSNumber::withNumber(msg[3] >> 5, 32)) != NULL) {
			port->setObject("PartnerType", n);
			n->release();
		}
		if (mode == 3 && rdo != 0) {
			if ((n = OSNumber::withNumber((rdo >> 28) & 0x7, 32)) != NULL) {
				port->setObject("PDObject", n);
				n->release();
			}
			if ((n = OSNumber::withNumber(((rdo >> 10) & 0x3ff) * 10, 32)) != NULL) {
				port->setObject("PDCurrentMilliamps", n);
				n->release();
			}
		}
		IOLog("PDQcomUCSI: connector %u connected, %s, %s, rdo 0x%08x, cci 0x%08x\n", conn,
		    source ? "source" : "sink", kOpModes[mode], rdo, fLastCci);
	} else {
		IOLog("PDQcomUCSI: connector %u not connected, cci 0x%08x\n", conn, fLastCci);
	}

	fPorts->replaceObject(conn - 1, port);
	port->release();
	if ((ports = OSArray::withArray(fPorts)) != NULL) {
		setProperty("Ports", ports);
		ports->release();
	}
}

void
PDQcomUCSI::worker(void)
{
	uint8_t msg[kMsgInLen];
	uint32_t cci = 0;
	uint16_t version;

	fGlink = PDQcomGlink::copy(120ULL * NSEC_PER_SEC);
	if (fGlink == NULL || fGlink->open(kChannel, receiveEntry, this, &fHandle) != kIOReturnSuccess) {
		IOLog("PDQcomUCSI: no glink channel %s, stopping\n", kChannel);
		goto done;
	}
	while (!fGlink->isReady(fHandle))
		IOSleep(200);
	IOLog("PDQcomUCSI: glink channel ready\n");

	if (!readBlock(&cci, msg)) {
		IOLog("PDQcomUCSI: no answer from the adsp, stopping\n");
		goto done;
	}
	IOLockLock(fLock);
	version = (uint16_t)(fBlock[0] | (fBlock[1] << 8));
	IOLockUnlock(fLock);

	// No PPM_RESET: the firmware set up the PPM at boot, and a reset can renegotiate the ports
	// and drop a disk behind them.
	if (!command(kCmdSetNotify | ((uint64_t)kNotifyInit << 16), NULL, kAckCommand) ||
	    !command(kCmdGetCapability, msg, kAckCommand)) {
		IOLog("PDQcomUCSI: cannot read the capability, stopping\n");
		goto done;
	}
	fNumConnectors = msg[4] < kMaxConnectors ? msg[4] : kMaxConnectors;
	IOLog("PDQcomUCSI: ucsi %x.%x, %u connectors\n", version >> 8, (version >> 4) & 0xf, fNumConnectors);
	for (unsigned c = 0; c < fNumConnectors; c++) {
		OSDictionary *empty = OSDictionary::withCapacity(1);

		if (empty != NULL) {
			fPorts->setObject(empty);
			empty->release();
		}
	}
	for (unsigned c = 1; c <= fNumConnectors; c++)
		updateConnector(c, kAckCommand);
	command(kCmdSetNotify | ((uint64_t)kNotifyAll << 16), NULL, kAckCommand);
	IOLockLock(fLock);
	fChanged = 0;
	IOLockUnlock(fLock);

	for (;;) {
		uint32_t changed = 0;

		while (changed == 0) {
			IOSleep(50);
			IOLockLock(fLock);
			changed = fChanged;
			fChanged = 0;
			IOLockUnlock(fLock);
		}
		for (unsigned c = 1; c <= fNumConnectors; c++) {
			if (changed & (1u << c))
				updateConnector(c, kAckConnector | kAckCommand);
		}
		// the status answers repeat the connector bits, they are not new changes
		IOLockLock(fLock);
		fChanged &= ~changed;
		IOLockUnlock(fLock);
	}
done:
	IOLog("PDQcomUCSI: thread ended\n");
	thread_terminate(current_thread());
}

static void
workerEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomUCSI *>(arg)->worker();
}

bool
PDQcomUCSI::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	if ((fLock = IOLockAlloc()) == NULL || (fPorts = OSArray::withCapacity(kMaxConnectors)) == NULL)
		return false;
	registerService();
	if (kernel_thread_start(workerEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomUCSI::free(void)
{
	if (fLock != NULL)
		IOLockFree(fLock);
	OSSafeReleaseNULL(fPorts);
	super::free();
}
