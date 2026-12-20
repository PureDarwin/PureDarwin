// PDQcomGlink.cpp - smp2p and glink over smem for the adsp of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The protocol follows openbsd sys/dev/fdt/qcsmptp.c and qcpas.c (ISC) and the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <pexpert/pexpert.h>

#include "PDQcomGlink.h"
#include "PDQcomSMEMService.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomGlink, IOService);

enum {
	kIpccBase = 0x408000,
	kIpccSize = 0x1000,
	kIpccSendId = 0x0c,
	kLpassClient = 3,
	kGlinkSignal = 0,
	kSmp2pSignal = 2,

	kSmp2pInItem = 0x1bb,
	kSmp2pOutItem = 0x1ad,
	kSmp2pMagic = 0x504d5324,
	kSmp2pVersion = 1,
	kSmp2pFeatureSsrAck = 1,
	kSmp2pFlagsRestartDone = 1,
	kSmp2pFlagsRestartAck = 2,
	kSmp2pMaxEntry = 16,
	kSmp2pWords = 0x154 / 4,
	kSmp2pSlaveReady = 2,

	kGlinkDescItem = 0x1de,
	kGlinkTxItem = 0x1df,
	kGlinkRxItem = 0x1e0,
	kGlinkDescSize = 32,
	kGlinkVersion = 1,
	kGlinkFeatureIntentReuse = 1,
	kGlinkIntentSize = 1024,
	kGlinkIntentCount = 5,
	kGlinkMaxChunk = 0x10000,

	kCmdVersion = 0,
	kCmdVersionAck = 1,
	kCmdOpen = 2,
	kCmdClose = 3,
	kCmdOpenAck = 4,
	kCmdIntent = 5,
	kCmdRxDone = 6,
	kCmdRxIntentReq = 7,
	kCmdRxIntentReqAck = 8,
	kCmdTxData = 9,
	kCmdCloseAck = 11,
	kCmdTxDataCont = 12,
	kCmdReadNotif = 13,
	kCmdRxDoneReuse = 14,

	kPollMs = 10,
	kGlinkWaitTicks = 1000,
	kMaxMessages = 256,
};

static const char kReadyResource[] = "PDQcomADSP";
static const char kRunningResource[] = "PDQcomADSPRunning";
static const char kRemoteName[] = "master-kernel";
static const char kPeerName[] = "slave-kernel";
static const char kWantedChannel[] = "PMIC_RTR_ADSP_APPS";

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

// first device tree node whose compatible list names want, retained
static IORegistryEntry *
findCompatible(const char *want)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane), *found = NULL, *e;
	OSIterator *it = root != NULL ? IORegistryIterator::iterateOver(root, gIODTPlane, kIORegistryIterateRecursively) : NULL;

	while (it != NULL && found == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		if (compatHas(OSDynamicCast(OSData, e->getProperty("compatible")), want)) {
			found = e;
			found->retain();
		}
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(root);
	return found;
}

// the client and signal cells of the first mailbox, <phandle client signal>
static bool
mboxCells(IORegistryEntry *node, unsigned *client, unsigned *signal)
{
	OSData *d = node != NULL ? OSDynamicCast(OSData, node->getProperty("mboxes")) : NULL;
	const uint32_t *c = d != NULL && d->getLength() == 12 ? (const uint32_t *)d->getBytesNoCopy() : NULL;

	if (c == NULL || c[1] > 0xff || c[2] > 0xff)
		return false;
	*client = c[1];
	*signal = c[2];
	return true;
}

static IORegistryEntry *
glinkEdge(void)
{
	IORegistryEntry *adsp = findCompatible("qcom,x1e80100-adsp-pas"), *edge = NULL, *e;
	OSIterator *it = adsp != NULL ? adsp->getChildIterator(gIODTPlane) : NULL;

	while (it != NULL && edge == NULL && (e = OSDynamicCast(IORegistryEntry, it->getNextObject())) != NULL) {
		if (strcmp(e->getName(gIODTPlane), "glink-edge") == 0) {
			edge = e;
			edge->retain();
		}
	}
	OSSafeReleaseNULL(it);
	OSSafeReleaseNULL(adsp);
	return edge;
}

static inline void
barrier(void)
{
	__asm__ volatile ("dmb sy" ::: "memory");
}

static void
nameWords(const volatile uint32_t *w, char name[17])
{
	for (unsigned i = 0; i < 4; i++) {
		uint32_t v = w[i];

		memcpy(name + 4 * i, &v, 4);
	}
	name[16] = '\0';
}

static void
smp2pLog(const uint32_t w[kSmp2pWords])
{
	uint32_t valid = w[3] >> 16;

	IOLog("PDQcomGlink: smp2p in: magic 0x%x version %u features 0x%x pids %u %u entries %u of %u flags 0x%x\n",
	    w[0], w[1] & 0xff, w[1] >> 8, w[2] & 0xffff, w[2] >> 16, valid, w[3] & 0xffff, w[4]);
	for (uint32_t e = 0; e < valid && e < kSmp2pMaxEntry; e++) {
		char name[17];

		memcpy(name, &w[5 + e * 5], 16);
		name[16] = '\0';
		IOLog("PDQcomGlink: smp2p in: entry %u \"%s\" value 0x%x\n", e, name, w[5 + e * 5 + 4]);
	}
}

PDQcomGlink *
PDQcomGlink::copy(uint64_t timeoutNs)
{
	OSDictionary *match = IOService::serviceMatching("PDQcomGlink");
	IOService *svc = match != NULL ? IOService::waitForMatchingService(match, timeoutNs) : NULL;
	PDQcomGlink *glink = OSDynamicCast(PDQcomGlink, svc);

	OSSafeReleaseNULL(match);
	if (glink == NULL)
		OSSafeReleaseNULL(svc);
	return glink;
}

void
PDQcomGlink::ring(unsigned client, unsigned signal)
{
	barrier();
	*(volatile uint32_t *)(fIpcc + kIpccSendId) = client << 16 | signal;
}

bool
PDQcomGlink::smp2pInit(void)
{
	uint32_t inSize = 0, outSize = 0;
	volatile uint32_t *in = (volatile uint32_t *)fSmem->getItem(kPDQcomSMEMHostAdsp, kSmp2pInItem, &inSize);
	volatile uint32_t *out = (volatile uint32_t *)fSmem->getItem(kPDQcomSMEMHostAdsp, kSmp2pOutItem, &outSize);
	const char *name = kRemoteName;
	char entry[16] = {};

	if (in == NULL || out == NULL || inSize < kSmp2pWords * 4 || outSize < kSmp2pWords * 4) {
		IOLog("PDQcomGlink: smp2p item 0x%x or 0x%x is missing or too small, smem allocation is not supported\n",
		    kSmp2pInItem, kSmp2pOutItem);
		return false;
	}
	fSmp2pIn = in;
	fSmp2pOut = out;

	// the old contents come from an earlier boot, so the item starts again from zero
	IOLog("PDQcomGlink: smp2p out item 0x%x had magic 0x%x version %u flags 0x%x, resetting\n", kSmp2pOutItem,
	    out[0], out[1] & 0xff, out[4]);
	for (unsigned i = 0; i < kSmp2pWords; i++)
		out[i] = 0;
	out[0] = kSmp2pMagic;
	out[2] = 0 | (uint32_t)kPDQcomSMEMHostAdsp << 16;
	out[3] = kSmp2pMaxEntry | 1u << 16;
	strlcpy(entry, name, sizeof(entry));
	for (unsigned i = 0; i < 4; i++) {
		uint32_t v;

		memcpy(&v, entry + 4 * i, 4);
		out[5 + i] = v;
	}
	// the last word to appear is the version, so the adsp sees a complete item
	out[1] = kSmp2pFeatureSsrAck << 8;
	barrier();
	out[1] = kSmp2pFeatureSsrAck << 8 | kSmp2pVersion;
	ring(fSmp2pClient, fSmp2pSignal);
	IOLog("PDQcomGlink: smp2p out item 0x%x ready, entry \"%s\", rang ipcc client %u signal %u\n", kSmp2pOutItem,
	    kRemoteName, fSmp2pClient, fSmp2pSignal);
	return true;
}

void
PDQcomGlink::smp2pPoll(void)
{
	uint32_t now[kSmp2pWords];
	uint32_t valid;
	bool ack;

	for (unsigned i = 0; i < kSmp2pWords; i++)
		now[i] = fSmp2pIn[i];
	if (!fSmp2pHaveLast || memcmp(now, fSmp2pLast, sizeof(now)) != 0) {
		smp2pLog(now);
		memcpy(fSmp2pLast, now, sizeof(now));
		fSmp2pHaveLast = true;
	}

	valid = now[3] >> 16;
	for (uint32_t e = 0; e < valid && e < kSmp2pMaxEntry; e++) {
		char name[17];

		nameWords(&fSmp2pIn[5 + e * 5], name);
		if (strcmp(name, kPeerName) == 0)
			fSlaveValue = now[5 + e * 5 + 4];
	}

	if (!fSmp2pNegotiated) {
		uint32_t mine = fSmp2pOut[1];

		if ((now[1] & 0xff) != (mine & 0xff))
			return;
		mine = (mine & 0xff) | ((mine >> 8) & (now[1] >> 8)) << 8;
		fSmp2pOut[1] = mine;
		fSmp2pNegotiated = true;
		IOLog("PDQcomGlink: smp2p negotiated, version %u features 0x%x\n", mine & 0xff, mine >> 8);
	}

	ack = (fSmp2pOut[1] >> 8 & kSmp2pFeatureSsrAck) != 0 && (now[4] & kSmp2pFlagsRestartDone) != 0;
	if (ack != fSsrAck) {
		uint32_t flags = fSmp2pOut[4];

		fSsrAck = ack;
		flags = ack ? flags | kSmp2pFlagsRestartAck : flags & ~(uint32_t)kSmp2pFlagsRestartAck;
		barrier();
		fSmp2pOut[4] = flags;
		ring(fSmp2pClient, fSmp2pSignal);
		IOLog("PDQcomGlink: smp2p restart ack %u\n", ack ? 1 : 0);
	}
}

uint32_t
PDQcomGlink::rxPending(void)
{
	uint32_t head = fDesc[3], tail = fDesc[2];

	if (head >= fRxLen || tail >= fRxLen) {
		IOLog("PDQcomGlink: rx indexes out of range: head 0x%x tail 0x%x\n", head, tail);
		return 0;
	}
	return (head >= tail ? head - tail : fRxLen - tail + head) - fRxOff;
}

bool
PDQcomGlink::rxRead(void *buf, uint32_t n)
{
	uint32_t pos = (fDesc[2] + fRxOff) % fRxLen;
	uint8_t *dst = (uint8_t *)buf;

	if (n > rxPending())
		return false;
	for (uint32_t i = 0; i < n; i++) {
		dst[i] = fRx[pos];
		if (++pos >= fRxLen)
			pos = 0;
	}
	fRxOff += n;
	return true;
}

void
PDQcomGlink::rxSkip(uint32_t n)
{
	uint32_t left = rxPending();

	fRxOff += n < left ? n : left;
}

// every message uses a multiple of 8 bytes of the fifo
void
PDQcomGlink::rxCommit(void)
{
	uint32_t used = (fRxOff + 7) & ~7u, tail = fDesc[2];

	tail = (tail + used) % fRxLen;
	barrier();
	fDesc[2] = tail;
	fRxOff = 0;
}

void
PDQcomGlink::rxResync(const char *why)
{
	uint32_t head = fDesc[3], tail = fDesc[2];

	IOLog("PDQcomGlink: glink rx dropped: %s, tail 0x%x head 0x%x\n", why, tail, head);
	fRxOff = 0;
	if (head < fRxLen) {
		barrier();
		fDesc[2] = head;
	}
}

bool
PDQcomGlink::txMsg(const void *a, uint32_t alen, const void *b, uint32_t blen, const void *c, uint32_t clen)
{
	uint32_t total = alen + blen + clen, used = (total + 7) & ~7u;
	uint32_t head = fDesc[1], tail = fDesc[0], space;
	const void *part[3] = { a, b, c };
	uint32_t len[3] = { alen, blen, clen };
	uint32_t pos = head;

	if (head >= fTxLen || tail >= fTxLen)
		return false;
	space = tail > head ? tail - head : fTxLen - head + tail;
	if (used + 8 > space)
		return false;
	for (unsigned p = 0; p < 3; p++) {
		const uint8_t *src = (const uint8_t *)part[p];

		for (uint32_t i = 0; src != NULL && i < len[p]; i++) {
			fTx[pos] = src[i];
			if (++pos >= fTxLen)
				pos = 0;
		}
	}
	for (uint32_t i = total; i < used; i++) {
		fTx[pos] = 0;
		if (++pos >= fTxLen)
			pos = 0;
	}
	barrier();
	fDesc[1] = pos;
	ring(fGlinkClient, fGlinkSignal);
	return true;
}

bool
PDQcomGlink::txCmd(uint16_t cmd, uint16_t p1, uint32_t p2)
{
	uint8_t hdr[8];

	memcpy(hdr, &cmd, 2);
	memcpy(hdr + 2, &p1, 2);
	memcpy(hdr + 4, &p2, 4);
	return txMsg(hdr, sizeof(hdr), NULL, 0, NULL, 0);
}

PDQcomGlink::Channel *
PDQcomGlink::byName(const char *name)
{
	for (unsigned i = 0; i < kMaxChannels; i++) {
		if (fCh[i].used && strcmp(fCh[i].name, name) == 0)
			return &fCh[i];
	}
	return NULL;
}

PDQcomGlink::Channel *
PDQcomGlink::byRcid(uint32_t rcid)
{
	for (unsigned i = 0; i < kMaxChannels; i++) {
		if (fCh[i].used && fCh[i].remoteOpen && fCh[i].rcid == rcid)
			return &fCh[i];
	}
	return NULL;
}

PDQcomGlink::Channel *
PDQcomGlink::byLcid(uint32_t lcid)
{
	return lcid >= 1 && lcid <= kMaxChannels && fCh[lcid - 1].used ? &fCh[lcid - 1] : NULL;
}

PDQcomGlink::Channel *
PDQcomGlink::allocChannel(const char *name)
{
	for (unsigned i = 0; i < kMaxChannels; i++) {
		if (!fCh[i].used) {
			bzero(&fCh[i], sizeof(fCh[i]));
			fCh[i].used = true;
			fCh[i].lcid = i + 1;
			strlcpy(fCh[i].name, name, kNameMax);
			return &fCh[i];
		}
	}
	return NULL;
}

void
PDQcomGlink::sendOpen(Channel *ch)
{
	uint8_t hdr[8];
	uint16_t cmd = kCmdOpen, lcid = (uint16_t)ch->lcid;
	uint32_t namelen = (uint32_t)strlen(ch->name) + 1;

	if (ch->openSent)
		return;
	memcpy(hdr, &cmd, 2);
	memcpy(hdr + 2, &lcid, 2);
	memcpy(hdr + 4, &namelen, 4);
	ch->openSent = txMsg(hdr, sizeof(hdr), ch->name, namelen, NULL, 0);
	IOLog("PDQcomGlink: open \"%s\" lcid %u: %s\n", ch->name, ch->lcid, ch->openSent ? "sent" : "no room in the fifo");
}

void
PDQcomGlink::onVersion(uint32_t version, uint32_t features)
{
	fRemoteVersion = version;
	fRemoteFeatures = features;
	IOLog("PDQcomGlink: remote version %u features 0x%x\n", version, features);
	if (version != kGlinkVersion) {
		IOLog("PDQcomGlink: unsupported glink version %u\n", version);
		return;
	}
	txCmd(kCmdVersionAck, kGlinkVersion, features & kGlinkFeatureIntentReuse);
	IOLog("PDQcomGlink: sent version ack %u features 0x%x\n", kGlinkVersion, features & kGlinkFeatureIntentReuse);
}

void
PDQcomGlink::onOpen(uint32_t rcid, uint32_t namelen)
{
	char name[kNameMax];
	uint32_t n = namelen < kNameMax - 1 ? namelen : kNameMax - 1;
	Channel *ch;

	bzero(name, sizeof(name));
	if (!rxRead(name, n)) {
		rxResync("short open");
		return;
	}
	rxSkip(namelen - n);
	rxCommit();
	name[kNameMax - 1] = '\0';

	ch = byName(name);
	if (ch == NULL)
		ch = allocChannel(name);
	if (ch == NULL) {
		IOLog("PDQcomGlink: remote opened \"%s\" rcid %u, no free channel slot\n", name, rcid);
		return;
	}
	ch->rcid = rcid;
	ch->remoteOpen = true;
	IOLog("PDQcomGlink: remote opened \"%s\" rcid %u%s\n", name, rcid, ch->wanted ? "" : ", left idle");
	txCmd(kCmdOpenAck, (uint16_t)rcid, 0);
	if (ch->wanted)
		sendOpen(ch);
}

void
PDQcomGlink::onOpenAck(uint32_t lcid)
{
	Channel *ch = byLcid(lcid);

	if (ch == NULL) {
		IOLog("PDQcomGlink: open ack for unknown lcid %u\n", lcid);
		return;
	}
	ch->localOpen = true;
	IOLog("PDQcomGlink: open ack for \"%s\" lcid %u, queueing %u intents of %u bytes\n", ch->name, lcid,
	    kGlinkIntentCount, kGlinkIntentSize);
	for (unsigned i = 0; i < kGlinkIntentCount; i++)
		advertiseIntent(ch, kGlinkIntentSize);
}

void
PDQcomGlink::advertiseIntent(Channel *ch, uint32_t size)
{
	uint8_t hdr[8], pair[8];
	uint16_t cmd = kCmdIntent, id16 = (uint16_t)ch->lcid;
	uint32_t one = 1, iid = ++ch->nextIntent;

	memcpy(hdr, &cmd, 2);
	memcpy(hdr + 2, &id16, 2);
	memcpy(hdr + 4, &one, 4);
	memcpy(pair, &size, 4);
	memcpy(pair + 4, &iid, 4);
	txMsg(hdr, sizeof(hdr), pair, sizeof(pair), NULL, 0);
}

// The adsp has no free buffer of ours, so it gets a new one and then the grant.
void
PDQcomGlink::onIntentReq(uint32_t rcid, uint32_t size)
{
	Channel *ch = byRcid(rcid);

	IOLog("PDQcomGlink: intent request on rcid %u for %u bytes\n", rcid, size);
	if (ch == NULL || !ch->localOpen)
		return;
	advertiseIntent(ch, size > kGlinkIntentSize ? size : kGlinkIntentSize);
	txCmd(kCmdRxIntentReqAck, (uint16_t)ch->lcid, 1);
}

void
PDQcomGlink::onClose(uint32_t rcid)
{
	Channel *ch = byRcid(rcid);

	IOLog("PDQcomGlink: remote closed rcid %u (\"%s\")\n", rcid, ch != NULL ? ch->name : "unknown");
	txCmd(kCmdCloseAck, (uint16_t)rcid, 0);
	if (ch != NULL) {
		ch->remoteOpen = false;
		ch->localOpen = false;
		ch->openSent = false;
		bzero(ch->remote, sizeof(ch->remote));
	}
}

void
PDQcomGlink::onIntent(uint32_t rcid, uint32_t count)
{
	Channel *ch = byRcid(rcid);

	for (uint32_t i = 0; i < count; i++) {
		uint32_t pair[2];

		if (!rxRead(pair, sizeof(pair))) {
			rxResync("short intent");
			return;
		}
		IOLog("PDQcomGlink: intent on rcid %u (\"%s\"): id %u size %u\n", rcid, ch != NULL ? ch->name : "unknown",
		    pair[1], pair[0]);
		for (unsigned k = 0; ch != NULL && k < kMaxIntents; k++) {
			if (!ch->remote[k].valid) {
				ch->remote[k].id = pair[1];
				ch->remote[k].size = pair[0];
				ch->remote[k].valid = true;
				ch->remote[k].inUse = false;
				break;
			}
		}
	}
	rxCommit();
}

void
PDQcomGlink::onData(uint32_t rcid, uint32_t iid, bool cont)
{
	Channel *ch = byRcid(rcid);
	uint32_t sizes[2], chunk, left;
	uint8_t *buf;
	bool done;

	if (!rxRead(sizes, sizeof(sizes))) {
		rxResync("short data header");
		return;
	}
	chunk = sizes[0];
	left = sizes[1];
	if (chunk > kGlinkMaxChunk || left > kGlinkMaxChunk) {
		rxResync("data chunk too large");
		return;
	}
	buf = (uint8_t *)IOMallocData(chunk != 0 ? chunk : 1);
	if (buf == NULL || !rxRead(buf, chunk)) {
		if (buf != NULL)
			IOFreeData(buf, chunk != 0 ? chunk : 1);
		rxResync("short data");
		return;
	}
	rxCommit();

	if (ch == NULL) {
		IOLog("PDQcomGlink: data for unknown rcid %u dropped\n", rcid);
	} else if (left == 0 && !cont) {
		if (!deliver(ch, buf, chunk))
			IOLog("PDQcomGlink: \"%s\": %u bytes, no receiver\n", ch->name, chunk);
	} else {
		if (!cont) {
			if (ch->chunk != NULL)
				IOFreeData(ch->chunk, ch->chunkCap);
			ch->chunkCap = chunk + left;
			ch->chunk = (uint8_t *)IOMallocData(ch->chunkCap);
			ch->chunkLen = 0;
		}
		if (ch->chunk != NULL && ch->chunkLen + chunk <= ch->chunkCap) {
			memcpy(ch->chunk + ch->chunkLen, buf, chunk);
			ch->chunkLen += chunk;
		}
		done = left == 0;
		if (done && ch->chunk != NULL) {
			deliver(ch, ch->chunk, ch->chunkLen);
			IOFreeData(ch->chunk, ch->chunkCap);
			ch->chunk = NULL;
			ch->chunkLen = ch->chunkCap = 0;
		}
		if (!done)
			ch = NULL;
	}
	IOFreeData(buf, chunk != 0 ? chunk : 1);
	if (ch != NULL)
		txCmd(kCmdRxDoneReuse, (uint16_t)ch->lcid, iid);
}

void
PDQcomGlink::onRxDone(uint32_t rcid, uint32_t iid, bool reuse)
{
	Channel *ch = byRcid(rcid);

	for (unsigned k = 0; ch != NULL && k < kMaxIntents; k++) {
		if (ch->remote[k].valid && ch->remote[k].id == iid) {
			ch->remote[k].inUse = false;
			if (!reuse)
				ch->remote[k].valid = false;
			return;
		}
	}
	IOLog("PDQcomGlink: rx done for unknown intent %u on rcid %u\n", iid, rcid);
}

bool
PDQcomGlink::glinkInit(void)
{
	uint32_t descSize = 0, txSize = 0, rxSize = 0;
	volatile uint32_t *desc = (volatile uint32_t *)fSmem->getItem(kPDQcomSMEMHostAdsp, kGlinkDescItem, &descSize);
	volatile uint8_t *tx = (volatile uint8_t *)fSmem->getItem(kPDQcomSMEMHostAdsp, kGlinkTxItem, &txSize);
	volatile uint8_t *rx = (volatile uint8_t *)fSmem->getItem(kPDQcomSMEMHostAdsp, kGlinkRxItem, &rxSize);

	if (desc == NULL || tx == NULL || rx == NULL || descSize != kGlinkDescSize || txSize < 64 || rxSize < 64) {
		IOLog("PDQcomGlink: glink items 0x%x 0x%x 0x%x are missing, smem allocation is not supported\n",
		    kGlinkDescItem, kGlinkTxItem, kGlinkRxItem);
		return false;
	}
	fDesc = desc;
	fTx = tx;
	fRx = rx;
	fTxLen = txSize;
	fRxLen = rxSize;
	IOLog("PDQcomGlink: glink fifos tx 0x%x bytes, rx 0x%x bytes\n", fTxLen, fRxLen);
	IOLog("PDQcomGlink: glink old indexes: tx tail 0x%x head 0x%x, rx tail 0x%x head 0x%x\n", desc[0], desc[1],
	    desc[2], desc[3]);

	// the adsp resets its own indexes when it boots and can queue its first messages before this
	desc[1] = 0;
	desc[2] = 0;
	barrier();
	fRxOff = 0;
	fGlinkUp = true;

	IOLog("PDQcomGlink: glink sending version %u features 0x%x, rang ipcc client %u signal %u\n", kGlinkVersion,
	    kGlinkFeatureIntentReuse, fGlinkClient, fGlinkSignal);
	txCmd(kCmdVersion, kGlinkVersion, kGlinkFeatureIntentReuse);
	return true;
}

void
PDQcomGlink::glinkPoll(void)
{
	for (unsigned n = 0; n < kMaxMessages && rxPending() >= 8; n++) {
		uint8_t hdr[8];
		uint16_t cmd, p1;
		uint32_t p2;

		rxRead(hdr, sizeof(hdr));
		memcpy(&cmd, hdr, 2);
		memcpy(&p1, hdr + 2, 2);
		memcpy(&p2, hdr + 4, 4);

		switch (cmd) {
		case kCmdVersion:
			rxCommit();
			onVersion(p1, p2);
			break;
		case kCmdVersionAck:
			rxCommit();
			IOLog("PDQcomGlink: remote version ack %u features 0x%x\n", p1, p2);
			break;
		case kCmdOpen:
			onOpen(p1, p2);
			break;
		case kCmdOpenAck:
			rxCommit();
			onOpenAck(p1);
			break;
		case kCmdClose:
			rxCommit();
			onClose(p1);
			break;
		case kCmdCloseAck:
			rxCommit();
			IOLog("PDQcomGlink: remote close ack for lcid %u\n", p1);
			break;
		case kCmdIntent:
			onIntent(p1, p2);
			break;
		case kCmdTxData:
		case kCmdTxDataCont:
			onData(p1, p2, cmd == kCmdTxDataCont);
			break;
		case kCmdRxDone:
		case kCmdRxDoneReuse:
			rxCommit();
			onRxDone(p1, p2, cmd == kCmdRxDoneReuse);
			break;
		case kCmdRxIntentReq:
			rxCommit();
			onIntentReq(p1, p2);
			break;
		case kCmdReadNotif:
		case kCmdRxIntentReqAck:
			rxCommit();
			break;
		default:
			IOLog("PDQcomGlink: unknown glink cmd %u p1 0x%x p2 0x%x\n", cmd, p1, p2);
			rxResync("unknown command");
			return;
		}
	}
}

static void logReceive(void *ctx, const uint8_t *data, uint32_t len);

// Each client on a shared channel gets every message and keeps the ones for its owner id.
// The first real client takes the place of the log listener.
void
PDQcomGlink::addListener(Channel *ch, RecvFn fn, void *ctx)
{
	unsigned i;

	for (i = 0; i < kMaxListeners; i++) {
		if (ch->fn[i] == NULL || ch->fn[i] == logReceive || (ch->fn[i] == fn && ch->ctx[i] == ctx))
			break;
	}
	if (i == kMaxListeners) {
		IOLog("PDQcomGlink: \"%s\" has %u listeners, one more is refused\n", ch->name, kMaxListeners);
		return;
	}
	ch->fn[i] = fn;
	ch->ctx[i] = ctx;
}

bool
PDQcomGlink::deliver(Channel *ch, const uint8_t *data, uint32_t len)
{
	bool any = false;

	for (unsigned i = 0; i < kMaxListeners; i++) {
		if (ch->fn[i] != NULL) {
			ch->fn[i](ch->ctx[i], data, len);
			any = true;
		}
	}
	return any;
}

IOReturn
PDQcomGlink::open(const char *name, RecvFn fn, void *ctx, void **handle)
{
	Channel *ch;

	if (name == NULL || handle == NULL || strlen(name) >= kNameMax)
		return kIOReturnBadArgument;
	IORecursiveLockLock(fLock);
	ch = byName(name);
	if (ch == NULL)
		ch = allocChannel(name);
	if (ch != NULL) {
		ch->wanted = true;
		addListener(ch, fn, ctx);
		if (fGlinkUp && ch->remoteOpen)
			sendOpen(ch);
	}
	IORecursiveLockUnlock(fLock);
	*handle = ch;
	return ch != NULL ? kIOReturnSuccess : kIOReturnNoResources;
}

bool
PDQcomGlink::isReady(void *handle)
{
	Channel *ch = (Channel *)handle;
	bool ready = false;

	if (ch < fCh || ch >= fCh + kMaxChannels)
		return false;
	IORecursiveLockLock(fLock);
	for (unsigned k = 0; ch->localOpen && k < kMaxIntents; k++) {
		if (ch->remote[k].valid && !ch->remote[k].inUse)
			ready = true;
	}
	IORecursiveLockUnlock(fLock);
	return ready;
}

IOReturn
PDQcomGlink::send(void *handle, const void *buf, uint32_t len)
{
	Channel *ch = (Channel *)handle;
	IOReturn ret = kIOReturnNoResources;

	if (ch < fCh || ch >= fCh + kMaxChannels || buf == NULL || len == 0 || len > kGlinkMaxChunk)
		return kIOReturnBadArgument;
	IORecursiveLockLock(fLock);
	if (!fGlinkUp || !ch->used || !ch->localOpen || !ch->remoteOpen) {
		ret = kIOReturnNotReady;
	} else {
		for (unsigned k = 0; k < kMaxIntents; k++) {
			uint8_t hdr[8];
			uint16_t cmd = kCmdTxData, lcid = (uint16_t)ch->lcid;
			uint32_t sizes[2] = { len, 0 };

			if (!ch->remote[k].valid || ch->remote[k].inUse || ch->remote[k].size < len)
				continue;
			memcpy(hdr, &cmd, 2);
			memcpy(hdr + 2, &lcid, 2);
			memcpy(hdr + 4, &ch->remote[k].id, 4);
			if (txMsg(hdr, sizeof(hdr), sizes, sizeof(sizes), buf, len)) {
				ch->remote[k].inUse = true;
				ret = kIOReturnSuccess;
			} else {
				ret = kIOReturnNoSpace;
			}
			break;
		}
	}
	IORecursiveLockUnlock(fLock);
	return ret;
}

static void
logReceive(void *ctx, const uint8_t *data, uint32_t len)
{
	char hex[3 * 16 + 1];
	uint32_t n = len < 16 ? len : 16;

	for (uint32_t i = 0; i < n; i++)
		snprintf(hex + 3 * i, 4, "%02x ", data[i]);
	hex[3 * n] = '\0';
	IOLog("PDQcomGlink: \"%s\" received %u bytes: %s\n", (const char *)ctx, len, hex);
}

void
PDQcomGlink::pollThread(void)
{
	IOService *res = NULL;
	OSDictionary *match = IOService::resourceMatching(kReadyResource);
	IORegistryEntry *edge, *smp2p;
	IOMemoryDescriptor *md;
	void *handle;
	unsigned waited = 0;
	bool glinkTried = false;

	IOLog("PDQcomGlink: waiting up to 120 s for the adsp (%s)\n", kReadyResource);
	res = match != NULL ? IOService::waitForMatchingService(match, 120ULL * NSEC_PER_SEC) : NULL;
	OSSafeReleaseNULL(match);
	if (res == NULL) {
		IOLog("PDQcomGlink: the adsp did not become ready, stopping\n");
		goto done;
	}
	OSSafeReleaseNULL(res);
	if (IOService::getResourceService()->getProperty(kRunningResource) == NULL) {
		IOLog("PDQcomGlink: the adsp is not running, stopping\n");
		goto done;
	}

	fSmem = PDQcomSMEMService::copy(60ULL * NSEC_PER_SEC);
	if (fSmem == NULL) {
		IOLog("PDQcomGlink: PDQcomSMEM did not appear, stopping\n");
		goto done;
	}

	fGlinkClient = kLpassClient;
	fGlinkSignal = kGlinkSignal;
	fSmp2pClient = kLpassClient;
	fSmp2pSignal = kSmp2pSignal;
	edge = glinkEdge();
	smp2p = IORegistryEntry::fromPath("/smp2p-adsp", gIODTPlane);
	if (!mboxCells(edge, &fGlinkClient, &fGlinkSignal)) {
		fGlinkClient = kLpassClient;
		fGlinkSignal = kGlinkSignal;
		IOLog("PDQcomGlink: no glink mailbox in the device tree, using ipcc client %u signal %u\n", fGlinkClient,
		    fGlinkSignal);
	}
	if (!mboxCells(smp2p, &fSmp2pClient, &fSmp2pSignal)) {
		fSmp2pClient = kLpassClient;
		fSmp2pSignal = kSmp2pSignal;
		IOLog("PDQcomGlink: no smp2p mailbox in the device tree, using ipcc client %u signal %u\n", fSmp2pClient,
		    fSmp2pSignal);
	}
	OSSafeReleaseNULL(edge);
	OSSafeReleaseNULL(smp2p);

	md = IOMemoryDescriptor::withPhysicalAddress(kIpccBase, kIpccSize, kIODirectionInOut);
	fIpccMap = md != NULL ? md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : NULL;
	OSSafeReleaseNULL(md);
	if (fIpccMap == NULL) {
		IOLog("PDQcomGlink: cannot map the ipcc registers, stopping\n");
		goto done;
	}
	fIpcc = (volatile uint8_t *)fIpccMap->getVirtualAddress();

	IORecursiveLockLock(fLock);
	open(kWantedChannel, logReceive, (void *)kWantedChannel, &handle);
	if (!smp2pInit()) {
		IORecursiveLockUnlock(fLock);
		goto done;
	}
	IORecursiveLockUnlock(fLock);

	IOLog("PDQcomGlink: polling smp2p and glink every %u ms, ipcc interrupts are not used\n", kPollMs);
	registerService();
	for (;;) {
		IOSleep(kPollMs);
		IORecursiveLockLock(fLock);
		smp2pPoll();
		if (!glinkTried && ((fSmp2pNegotiated && (fSlaveValue & kSmp2pSlaveReady)) || ++waited >= kGlinkWaitTicks)) {
			glinkTried = true;
			if (!(fSlaveValue & kSmp2pSlaveReady))
				IOLog("PDQcomGlink: slave-kernel never reached 0x%x (is 0x%x), starting glink anyway\n",
				    kSmp2pSlaveReady, fSlaveValue);
			glinkInit();
		}
		if (fGlinkUp)
			glinkPoll();
		IORecursiveLockUnlock(fLock);
	}
done:
	IOLog("PDQcomGlink: poll thread ended\n");
	thread_terminate(current_thread());
}

static void
pollEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomGlink *>(arg)->pollThread();
}

bool
PDQcomGlink::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	// the platform expert can replace the root compatible, the board's own list stays in pd,board-compatible
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	fLock = IORecursiveLockAlloc();
	if (fLock == NULL || kernel_thread_start(pollEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomGlink::free(void)
{
	if (fLock != NULL)
		IORecursiveLockFree(fLock);
	OSSafeReleaseNULL(fIpccMap);
	super::free();
}
