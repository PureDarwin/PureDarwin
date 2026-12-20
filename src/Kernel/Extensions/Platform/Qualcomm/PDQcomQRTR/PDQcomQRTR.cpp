// PDQcomQRTR.cpp - qrtr router over glink for the adsp of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The control messages follow github.com/linux-msm/qrtr (BSD-3-Clause) and the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>

#include "PDQcomQRTR.h"
#include "PDQcomGlink.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomQRTR, IOService);

enum {
	kVersion = 1,

	kTypeData = 1,
	kTypeHello = 2,
	kTypeBye = 3,
	kTypeNewServer = 4,
	kTypeDelServer = 5,
	kTypeDelClient = 6,
	kTypeResumeTx = 7,
	kTypeNewLookup = 10,
	kTypeDelLookup = 11,

	kReadyMs = 120000,
	kSendTries = 1000,
	kSummaryMs = 5000,
};

static const char kRunningResource[] = "PDQcomADSPRunning";
static const char kChannel[] = "IPCRTR";

static inline uint32_t
rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void
wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

// the instance word of a control message holds the instance in its upper 24 bits and the version below
static inline uint32_t
rawInstance(uint32_t version, uint32_t instance)
{
	return instance << 8 | (version & 0xff);
}

PDQcomQRTR *
PDQcomQRTR::copy(uint64_t timeoutNs)
{
	OSDictionary *match = IOService::serviceMatching("PDQcomQRTR");
	IOService *svc = match != NULL ? IOService::waitForMatchingService(match, timeoutNs) : NULL;
	PDQcomQRTR *qrtr = OSDynamicCast(PDQcomQRTR, svc);

	OSSafeReleaseNULL(match);
	if (qrtr == NULL)
		OSSafeReleaseNULL(svc);
	return qrtr;
}

bool
PDQcomQRTR::match(const PDQcomQRTRServer *s, uint32_t service, uint32_t version, uint32_t instance)
{
	return (service == 0 || s->service == service) && (version == kPDQcomQRTRAny || s->version == version) &&
	    (instance == kPDQcomQRTRAny || s->instance == instance);
}

IOReturn
PDQcomQRTR::openPort(uint32_t wanted, PortFn fn, void *ctx, uint32_t *port)
{
	IOReturn ret = kIOReturnNoResources;

	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxPorts && wanted != 0; i++) {
		if (fPorts[i].used && fPorts[i].port == wanted) {
			IOLockUnlock(fLock);
			return kIOReturnBusy;
		}
	}
	for (unsigned i = 0; i < kMaxPorts; i++) {
		if (fPorts[i].used)
			continue;
		fPorts[i].used = true;
		fPorts[i].port = wanted != 0 ? wanted : fNextPort++;
		fPorts[i].fn = fn;
		fPorts[i].ctx = ctx;
		*port = fPorts[i].port;
		ret = kIOReturnSuccess;
		break;
	}
	IOLockUnlock(fLock);
	return ret;
}

void
PDQcomQRTR::closePort(uint32_t port)
{
	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxPorts; i++) {
		if (fPorts[i].used && fPorts[i].port == port)
			bzero(&fPorts[i], sizeof(fPorts[i]));
	}
	IOLockUnlock(fLock);
}

// Packets are padded to 4 bytes. The size field holds the length without the padding.
IOReturn
PDQcomQRTR::sendPacket(uint32_t type, uint32_t srcNode, uint32_t srcPort, uint32_t dstNode, uint32_t dstPort,
    const void *payload, uint32_t len)
{
	uint32_t total = (kHeaderLen + len + 3) & ~3u;
	TxItem *item;

	if (len > kMaxPacket - kHeaderLen)
		return kIOReturnBadArgument;
	item = (TxItem *)IOMalloc(sizeof(TxItem) + total);
	if (item == NULL)
		return kIOReturnNoMemory;
	bzero(item, sizeof(TxItem) + total);
	item->len = total;
	wr32(item->data + 0, kVersion);
	wr32(item->data + 4, type);
	wr32(item->data + 8, srcNode);
	wr32(item->data + 12, srcPort);
	wr32(item->data + 16, 0);
	wr32(item->data + 20, len);
	wr32(item->data + 24, dstNode);
	wr32(item->data + 28, dstPort);
	memcpy(item->data + kHeaderLen, payload, len);

	IOLockLock(fLock);
	if (!fLinkUp) {
		IOLockUnlock(fLock);
		IOFree(item, sizeof(TxItem) + total);
		return kIOReturnNotReady;
	}
	if (fTxTail != NULL)
		fTxTail->next = item;
	else
		fTxHead = item;
	fTxTail = item;
	IOLockUnlock(fLock);
	IOLockWakeup(fLock, &fTxHead, false);
	return kIOReturnSuccess;
}

IOReturn
PDQcomQRTR::send(uint32_t srcPort, uint32_t node, uint32_t port, const void *data, uint32_t len)
{
	return sendPacket(kTypeData, kPDQcomQRTRNodeLocal, srcPort, node, port, data, len);
}

// A control message is the command word and four words for a server or a client.
void
PDQcomQRTR::sendCtrl(uint32_t cmd, uint32_t dstNode, uint32_t dstPort, const PDQcomQRTRServer *srv)
{
	uint8_t pkt[kCtrlLen];

	bzero(pkt, sizeof(pkt));
	wr32(pkt, cmd);
	if (srv != NULL) {
		wr32(pkt + 4, srv->service);
		wr32(pkt + 8, rawInstance(srv->version, srv->instance));
		wr32(pkt + 12, srv->node);
		wr32(pkt + 16, srv->port);
	}
	sendPacket(cmd, kPDQcomQRTRNodeLocal, kPDQcomQRTRPortCtrl, dstNode, dstPort, pkt, sizeof(pkt));
}

void
PDQcomQRTR::announce(const PDQcomQRTRServer *srv, uint32_t dstNode, uint32_t dstPort)
{
	sendCtrl(kTypeNewServer, dstNode, dstPort, srv);
}

bool
PDQcomQRTR::findServer(uint32_t service, uint32_t version, uint32_t instance, PDQcomQRTRServer *out)
{
	bool found = false;

	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers && !found; i++) {
		if (fServers[i].used && match(&fServers[i].s, service, version, instance)) {
			*out = fServers[i].s;
			found = true;
		}
	}
	IOLockUnlock(fLock);
	return found;
}

bool
PDQcomQRTR::waitServer(uint32_t service, uint32_t version, uint32_t instance, uint32_t timeoutMs,
    PDQcomQRTRServer *out)
{
	for (uint32_t waited = 0;; waited += 20) {
		if (findServer(service, version, instance, out))
			return true;
		if (waited >= timeoutMs)
			return false;
		IOSleep(20);
	}
}

IOReturn
PDQcomQRTR::publish(uint32_t service, uint32_t version, uint32_t instance, uint32_t port)
{
	PDQcomQRTRServer srv = { service, version, instance, kPDQcomQRTRNodeLocal, port };
	IOReturn ret = kIOReturnNoResources;
	uint32_t remote;

	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (!fServers[i].used) {
			fServers[i].used = true;
			fServers[i].s = srv;
			ret = kIOReturnSuccess;
			break;
		}
	}
	remote = fHelloSeen ? fRemoteNode : 0;
	IOLockUnlock(fLock);
	if (ret == kIOReturnSuccess)
		IOLog("PDQcomQRTR: publish service %u version %u instance %u port %u\n", service, version, instance, port);
	if (ret == kIOReturnSuccess && remote != 0)
		announce(&srv, remote, kPDQcomQRTRPortCtrl);
	return ret;
}

// Both sides say hello. After that the adsp learns the servers of this node.
void
PDQcomQRTR::onHello(uint32_t node)
{
	PDQcomQRTRServer local[kMaxServers];
	unsigned n = 0;
	bool reply;

	IOLockLock(fLock);
	reply = !fHelloSent;
	fHelloSent = true;
	fHelloSeen = true;
	fRemoteNode = node;
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (fServers[i].used && fServers[i].s.node == kPDQcomQRTRNodeLocal)
			local[n++] = fServers[i].s;
	}
	IOLockUnlock(fLock);

	IOLog("PDQcomQRTR: hello from node %u\n", node);
	if (reply)
		sendCtrl(kTypeHello, node, kPDQcomQRTRPortCtrl, NULL);
	for (unsigned i = 0; i < n; i++)
		announce(&local[i], node, kPDQcomQRTRPortCtrl);
}

void
PDQcomQRTR::onNewServer(const PDQcomQRTRServer *srv)
{
	bool known = false;
	bool stored = false;
	unsigned total = 0;
	Lookup lookups[kMaxLookups];
	unsigned nl = 0;

	// an empty server marks the end of a lookup
	if (srv->service == 0)
		return;
	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (fServers[i].used && fServers[i].s.node == srv->node && fServers[i].s.port == srv->port &&
		    fServers[i].s.service == srv->service && fServers[i].s.instance == srv->instance) {
			fServers[i].s = *srv;
			known = true;
		}
	}
	for (unsigned i = 0; i < kMaxServers && !known; i++) {
		if (!fServers[i].used) {
			fServers[i].used = true;
			fServers[i].s = *srv;
			stored = true;
			break;
		}
	}
	for (unsigned i = 0; i < kMaxServers; i++)
		total += fServers[i].used ? 1 : 0;
	for (unsigned i = 0; i < kMaxLookups; i++) {
		if (fLookups[i].used && fLookups[i].node != srv->node)
			lookups[nl++] = fLookups[i];
	}
	IOLockUnlock(fLock);

	if (!known && !stored) {
		IOLog("PDQcomQRTR: server table is full, service %u dropped\n", srv->service);
		return;
	}
	if (!known)
		IOLog("PDQcomQRTR: server %u: service %u version %u instance %u node %u port %u\n", total, srv->service,
		    srv->version, srv->instance, srv->node, srv->port);
	// tell the waiting lookups of the adsp, if any
	for (unsigned i = 0; i < nl && !known; i++) {
		if (match(srv, lookups[i].service, lookups[i].version, lookups[i].instance))
			announce(srv, lookups[i].node, lookups[i].port);
	}
}

void
PDQcomQRTR::onDelServer(const PDQcomQRTRServer *srv)
{
	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (fServers[i].used && fServers[i].s.node == srv->node && fServers[i].s.port == srv->port &&
		    fServers[i].s.service == srv->service && fServers[i].s.instance == srv->instance)
			bzero(&fServers[i], sizeof(fServers[i]));
	}
	IOLockUnlock(fLock);
	IOLog("PDQcomQRTR: server removed: service %u version %u instance %u node %u port %u\n", srv->service,
	    srv->version, srv->instance, srv->node, srv->port);
}

void
PDQcomQRTR::onBye(uint32_t node)
{
	unsigned gone = 0;

	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (fServers[i].used && fServers[i].s.node == node) {
			bzero(&fServers[i], sizeof(fServers[i]));
			gone++;
		}
	}
	for (unsigned i = 0; i < kMaxLookups; i++) {
		if (fLookups[i].used && fLookups[i].node == node)
			bzero(&fLookups[i], sizeof(fLookups[i]));
	}
	IOLockUnlock(fLock);
	IOLog("PDQcomQRTR: node %u said bye, %u servers removed\n", node, gone);
}

// The reply is one new server per match and then an empty one.
void
PDQcomQRTR::onNewLookup(uint32_t node, uint32_t port, uint32_t service, uint32_t raw)
{
	PDQcomQRTRServer found[kMaxServers];
	uint32_t version = raw & 0xff, instance = raw >> 8;
	unsigned n = 0;
	bool stored = false;

	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (fServers[i].used && fServers[i].s.node != node && match(&fServers[i].s, service, version, instance))
			found[n++] = fServers[i].s;
	}
	for (unsigned i = 0; i < kMaxLookups && !stored; i++) {
		if (!fLookups[i].used) {
			fLookups[i].used = true;
			fLookups[i].node = node;
			fLookups[i].port = port;
			fLookups[i].service = service;
			fLookups[i].version = version;
			fLookups[i].instance = instance;
			stored = true;
		}
	}
	IOLockUnlock(fLock);

	IOLog("PDQcomQRTR: lookup from node %u port %u: service %u version %u instance %u, %u local matches\n", node, port,
	    service, version, instance, n);
	for (unsigned i = 0; i < n; i++)
		announce(&found[i], node, port);
	PDQcomQRTRServer none = { 0, 0, 0, 0, 0 };
	announce(&none, node, port);
}

// Runs on the glink poll thread.
void
PDQcomQRTR::receive(const uint8_t *data, uint32_t len)
{
	uint32_t version, type, srcNode, srcPort, confirm, size, dstNode, dstPort;
	const uint8_t *body;

	if (fLogged < 8) {
		char hex[3 * 36 + 1];
		uint32_t n = len < 36 ? len : 36;

		for (uint32_t i = 0; i < n; i++)
			snprintf(hex + 3 * i, 4, "%02x ", data[i]);
		hex[3 * n] = '\0';
		fLogged++;
		IOLog("PDQcomQRTR: packet of %u bytes: %s\n", len, hex);
	}
	if (len < kHeaderLen)
		return;
	version = rd32(data);
	type = rd32(data + 4);
	srcNode = rd32(data + 8);
	srcPort = rd32(data + 12);
	confirm = rd32(data + 16);
	size = rd32(data + 20);
	dstNode = rd32(data + 24);
	dstPort = rd32(data + 28);
	if (version != kVersion || size > len - kHeaderLen) {
		IOLog("PDQcomQRTR: dropped a packet of %u bytes, version %u size %u\n", len, version, size);
		return;
	}
	body = data + kHeaderLen;

	if (dstPort == kPDQcomQRTRPortCtrl || type != kTypeData) {
		uint32_t cmd = size >= 4 ? rd32(body) : type;
		PDQcomQRTRServer srv = { 0, 0, 0, 0, 0 };

		if (size >= kCtrlLen) {
			srv.service = rd32(body + 4);
			srv.version = rd32(body + 8) & 0xff;
			srv.instance = rd32(body + 8) >> 8;
			srv.node = rd32(body + 12);
			srv.port = rd32(body + 16);
		}
		switch (cmd) {
		case kTypeHello:
			onHello(srcNode);
			break;
		case kTypeBye:
			onBye(srcNode);
			break;
		case kTypeNewServer:
			onNewServer(&srv);
			break;
		case kTypeDelServer:
			onDelServer(&srv);
			break;
		case kTypeNewLookup:
			if (size >= kCtrlLen)
				onNewLookup(srcNode, srcPort, srv.service, rd32(body + 8));
			break;
		case kTypeDelLookup:
		case kTypeDelClient:
		case kTypeResumeTx:
			break;
		default:
			IOLog("PDQcomQRTR: control command %u from node %u port %u ignored\n", cmd, srcNode, srcPort);
			break;
		}
		return;
	}

	if (dstNode != kPDQcomQRTRNodeLocal && dstNode != kPDQcomQRTRNodeBcast)
		return;
	{
		PortFn fn = NULL;
		void *ctx = NULL;

		IOLockLock(fLock);
		for (unsigned i = 0; i < kMaxPorts; i++) {
			if (fPorts[i].used && fPorts[i].port == dstPort) {
				fn = fPorts[i].fn;
				ctx = fPorts[i].ctx;
			}
		}
		IOLockUnlock(fLock);
		if (fn != NULL)
			fn(ctx, srcNode, srcPort, body, size);
		if (confirm != 0) {
			uint8_t resume[kCtrlLen];

			bzero(resume, sizeof(resume));
			wr32(resume, kTypeResumeTx);
			wr32(resume + 4, kPDQcomQRTRNodeLocal);
			wr32(resume + 8, dstPort);
			sendPacket(kTypeResumeTx, kPDQcomQRTRNodeLocal, dstPort, srcNode, kPDQcomQRTRPortCtrl, resume,
			    sizeof(resume));
		}
	}
}

void
PDQcomQRTR::logServers(void)
{
	unsigned remote = 0, local = 0;

	IOLockLock(fLock);
	for (unsigned i = 0; i < kMaxServers; i++) {
		if (!fServers[i].used)
			continue;
		if (fServers[i].s.node == kPDQcomQRTRNodeLocal)
			local++;
		else
			remote++;
	}
	IOLockUnlock(fLock);
	IOLog("PDQcomQRTR: %u services on node %u, %u local\n", remote, fRemoteNode, local);
}

static void
receiveEntry(void *ctx, const uint8_t *data, uint32_t len)
{
	static_cast<PDQcomQRTR *>(ctx)->receive(data, len);
}

void
PDQcomQRTR::txThread(void)
{
	for (;;) {
		TxItem *item;
		IOReturn ret = kIOReturnNoResources;

		IOLockLock(fLock);
		while (fTxHead == NULL)
			IOLockSleep(fLock, &fTxHead, THREAD_UNINT);
		item = fTxHead;
		fTxHead = item->next;
		if (fTxHead == NULL)
			fTxTail = NULL;
		IOLockUnlock(fLock);

		// the adsp frees a receive buffer as it reads, so a full set of buffers clears by itself
		for (unsigned tries = 0; tries < kSendTries; tries++) {
			ret = fHandle != NULL ? fGlink->send(fHandle, item->data, item->len) : kIOReturnNotReady;
			if (ret != kIOReturnNoResources && ret != kIOReturnNoSpace && ret != kIOReturnNotReady)
				break;
			IOSleep(2);
		}
		if (ret != kIOReturnSuccess)
			IOLog("PDQcomQRTR: a packet of %u bytes was not sent (0x%x)\n", item->len, ret);
		IOFree(item, sizeof(TxItem) + item->len);
	}
}

static void
txEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomQRTR *>(arg)->txThread();
}

void
PDQcomQRTR::mainThread(void)
{
	OSDictionary *match = IOService::resourceMatching(kRunningResource);
	IOService *res = match != NULL ? IOService::waitForMatchingService(match, (uint64_t)kReadyMs * NSEC_PER_MSEC) : NULL;
	thread_t th;
	void *handle = NULL;
	bool sendHello;

	OSSafeReleaseNULL(match);
	if (res == NULL) {
		IOLog("PDQcomQRTR: the adsp is not running, stopping\n");
		goto done;
	}
	OSSafeReleaseNULL(res);

	fGlink = PDQcomGlink::copy(120ULL * NSEC_PER_SEC);
	if (fGlink == NULL || kernel_thread_start(txEntry, this, &th) != KERN_SUCCESS) {
		IOLog("PDQcomQRTR: PDQcomGlink did not appear, stopping\n");
		goto done;
	}
	thread_deallocate(th);
	// packets queue from here on and the transmit thread waits for the channel
	IOLockLock(fLock);
	fLinkUp = true;
	IOLockUnlock(fLock);
	if (fGlink->open(kChannel, receiveEntry, this, &handle) != kIOReturnSuccess) {
		IOLog("PDQcomQRTR: cannot open %s, stopping\n", kChannel);
		goto done;
	}
	fHandle = handle;
	for (unsigned waited = 0; !fGlink->isReady(fHandle); waited += 100) {
		if (waited >= kReadyMs) {
			IOLog("PDQcomQRTR: %s did not open, stopping\n", kChannel);
			goto done;
		}
		IOSleep(100);
	}

	IOLockLock(fLock);
	sendHello = !fHelloSent;
	fHelloSent = true;
	IOLockUnlock(fLock);
	IOLog("PDQcomQRTR: %s is open as node %u\n", kChannel, kPDQcomQRTRNodeLocal);
	if (sendHello)
		sendCtrl(kTypeHello, kPDQcomQRTRNodeBcast, kPDQcomQRTRPortCtrl, NULL);
	registerService();

	IOSleep(kSummaryMs);
	logServers();
	IOSleep(4 * kSummaryMs);
	logServers();
done:
	thread_terminate(current_thread());
}

static void
mainEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomQRTR *>(arg)->mainThread();
}

bool
PDQcomQRTR::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	// the platform expert can replace the root compatible, the board's own list stays in pd,board-compatible
	bool x1e = root != NULL && (PDQcomCompatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    PDQcomCompatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	fLock = IOLockAlloc();
	fNextPort = kFirstPort;
	if (fLock == NULL || kernel_thread_start(mainEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomQRTR::free(void)
{
	if (fLock != NULL)
		IOLockFree(fLock);
	super::free();
}
