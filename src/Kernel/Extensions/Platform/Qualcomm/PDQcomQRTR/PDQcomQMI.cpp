// PDQcomQMI.cpp - qmi messages and a client over qrtr
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The wire format follows github.com/linux-msm/qrtr lib/qmi.c (BSD-3-Clause).

#include <IOKit/IOLib.h>

#include "PDQcomQMI.h"

#define super OSObject
OSDefineMetaClassAndStructors(PDQcomQMIClient, OSObject);

static inline uint16_t
rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static inline void
wr16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

bool
PDQcomQMIMessage::parse(const uint8_t *data, uint32_t len, PDQcomQMIMessage *m)
{
	if (len < kPDQcomQMIHeaderLen)
		return false;
	m->type = data[0];
	m->txn = rd16(data + 1);
	m->msgId = rd16(data + 3);
	m->tlvLen = rd16(data + 5);
	// the transport can pad the packet to 4 bytes
	if (m->tlvLen > len - kPDQcomQMIHeaderLen)
		return false;
	m->tlvs = data + kPDQcomQMIHeaderLen;
	return true;
}

bool
PDQcomQMIMessage::find(uint8_t tlvType, const uint8_t **val, uint32_t *len) const
{
	uint32_t off = 0;

	while (off + 3 <= tlvLen) {
		uint32_t n = rd16(tlvs + off + 1);

		if (off + 3 + n > tlvLen)
			return false;
		if (tlvs[off] == tlvType) {
			*val = tlvs + off + 3;
			*len = n;
			return true;
		}
		off += 3 + n;
	}
	return false;
}

bool
PDQcomQMIMessage::getU8(uint8_t tlvType, uint8_t *v) const
{
	const uint8_t *p;
	uint32_t n;

	if (!find(tlvType, &p, &n) || n < 1)
		return false;
	*v = p[0];
	return true;
}

bool
PDQcomQMIMessage::getU16(uint8_t tlvType, uint16_t *v) const
{
	const uint8_t *p;
	uint32_t n;

	if (!find(tlvType, &p, &n) || n < 2)
		return false;
	*v = rd16(p);
	return true;
}

bool
PDQcomQMIMessage::getU32(uint8_t tlvType, uint32_t *v) const
{
	const uint8_t *p;
	uint32_t n;

	if (!find(tlvType, &p, &n) || n < 4)
		return false;
	*v = (uint32_t)rd16(p) | (uint32_t)rd16(p + 2) << 16;
	return true;
}

bool
PDQcomQMIMessage::succeeded(uint16_t *error) const
{
	const uint8_t *p;
	uint32_t n;

	if (!find(kPDQcomQMIResultTlv, &p, &n) || n < 4)
		return false;
	if (error != NULL)
		*error = rd16(p + 2);
	return rd16(p) == kPDQcomQMIResultSuccess;
}

void
PDQcomQMIEncoder::init(uint8_t *b, uint32_t c)
{
	buf = b;
	cap = c;
	len = kPDQcomQMIHeaderLen;
	ok = c >= kPDQcomQMIHeaderLen;
}

void
PDQcomQMIEncoder::tlv(uint8_t tlvType, const void *val, uint32_t n)
{
	if (!ok || n > 0xffff || len + 3 + n > cap) {
		ok = false;
		return;
	}
	buf[len] = tlvType;
	wr16(buf + len + 1, (uint16_t)n);
	memcpy(buf + len + 3, val, n);
	len += 3 + n;
}

void
PDQcomQMIEncoder::u8(uint8_t tlvType, uint8_t v)
{
	tlv(tlvType, &v, 1);
}

void
PDQcomQMIEncoder::u16(uint8_t tlvType, uint16_t v)
{
	uint8_t b[2];

	wr16(b, v);
	tlv(tlvType, b, 2);
}

void
PDQcomQMIEncoder::u32(uint8_t tlvType, uint32_t v)
{
	uint8_t b[4];

	wr16(b, (uint16_t)v);
	wr16(b + 2, (uint16_t)(v >> 16));
	tlv(tlvType, b, 4);
}

void
PDQcomQMIEncoder::string(uint8_t tlvType, const char *s)
{
	tlv(tlvType, s, (uint32_t)strlen(s));
}

void
PDQcomQMIEncoder::result(uint16_t res, uint16_t error)
{
	uint8_t b[4];

	wr16(b, res);
	wr16(b + 2, error);
	tlv(kPDQcomQMIResultTlv, b, 4);
}

uint32_t
PDQcomQMIEncoder::finish(uint8_t type, uint16_t txn, uint16_t msgId)
{
	if (!ok)
		return 0;
	buf[0] = type;
	wr16(buf + 1, txn);
	wr16(buf + 3, msgId);
	wr16(buf + 5, (uint16_t)(len - kPDQcomQMIHeaderLen));
	return len;
}

IOReturn
PDQcomQMISend(PDQcomQRTR *qrtr, uint32_t srcPort, uint32_t node, uint32_t port, PDQcomQMIEncoder *e, uint8_t type,
    uint16_t txn, uint16_t msgId)
{
	uint32_t n = e->finish(type, txn, msgId);

	if (n == 0)
		return kIOReturnNoSpace;
	return qrtr->send(srcPort, node, port, e->buf, n);
}

static void
clientRx(void *ctx, uint32_t node, uint32_t port, const uint8_t *data, uint32_t len)
{
	static_cast<PDQcomQMIClient *>(ctx)->receive(node, port, data, len);
}

PDQcomQMIClient *
PDQcomQMIClient::withService(PDQcomQRTR *qrtr, uint32_t service, uint32_t version, uint32_t instance,
    uint32_t timeoutMs)
{
	PDQcomQMIClient *c = OSTypeAlloc(PDQcomQMIClient);

	if (c == NULL || !c->init())
		goto fail;
	c->fQrtr = qrtr;
	c->fLock = IOLockAlloc();
	c->fReqLock = IOLockAlloc();
	if (c->fLock == NULL || c->fReqLock == NULL)
		goto fail;
	if (!qrtr->waitServer(service, version, instance, timeoutMs, &c->fServer))
		goto fail;
	if (qrtr->openPort(0, clientRx, c, &c->fPort) != kIOReturnSuccess)
		goto fail;
	return c;
fail:
	OSSafeReleaseNULL(c);
	return NULL;
}

void
PDQcomQMIClient::free(void)
{
	if (fPort != 0 && fQrtr != NULL)
		fQrtr->closePort(fPort);
	if (fLock != NULL)
		IOLockFree(fLock);
	if (fReqLock != NULL)
		IOLockFree(fReqLock);
	super::free();
}

void
PDQcomQMIClient::setIndicationHandler(IndFn fn, void *ctx)
{
	IOLockLock(fLock);
	fInd = fn;
	fIndCtx = ctx;
	IOLockUnlock(fLock);
}

void
PDQcomQMIClient::receive(uint32_t node, uint32_t port, const uint8_t *data, uint32_t len)
{
	PDQcomQMIMessage m;
	IndFn ind = NULL;
	void *indCtx = NULL;

	if (node != fServer.node || port != fServer.port || !PDQcomQMIMessage::parse(data, len, &m))
		return;
	IOLockLock(fLock);
	if (m.type == kPDQcomQMIResponse && fWaiting && !fRespReady && m.txn == fWantTxn && len <= kRespMax) {
		memcpy(fResp, data, len);
		fRespLen = len;
		fRespReady = true;
	} else if (m.type == kPDQcomQMIIndication) {
		ind = fInd;
		indCtx = fIndCtx;
	}
	IOLockUnlock(fLock);
	if (ind != NULL)
		ind(indCtx, &m);
}

IOReturn
PDQcomQMIClient::request(uint16_t msgId, PDQcomQMIEncoder *e, uint32_t timeoutMs, PDQcomQMIMessage *resp)
{
	IOReturn ret;
	bool done = false;
	uint16_t txn;

	IOLockLock(fReqLock);
	IOLockLock(fLock);
	// a zero id is reserved
	if (++fTxn == 0)
		fTxn = 1;
	txn = fTxn;
	fWantTxn = txn;
	fWaiting = true;
	fRespReady = false;
	IOLockUnlock(fLock);

	ret = PDQcomQMISend(fQrtr, fPort, fServer.node, fServer.port, e, kPDQcomQMIRequest, txn, msgId);
	for (uint32_t waited = 0; ret == kIOReturnSuccess && waited < timeoutMs && !done; waited += 2) {
		IOSleep(2);
		IOLockLock(fLock);
		done = fRespReady;
		IOLockUnlock(fLock);
	}
	IOLockLock(fLock);
	fWaiting = false;
	IOLockUnlock(fLock);
	if (ret == kIOReturnSuccess)
		ret = done && PDQcomQMIMessage::parse(fResp, fRespLen, resp) ? kIOReturnSuccess : kIOReturnTimeout;
	IOLockUnlock(fReqLock);
	return ret;
}
