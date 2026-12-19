// PDQcomQMI.h - qmi messages and a client over qrtr
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The wire format follows github.com/linux-msm/qrtr lib/qmi.c (BSD-3-Clause).
#ifndef PD_QCOM_QMI_H
#define PD_QCOM_QMI_H

#include <libkern/c++/OSObject.h>
#include <IOKit/IOLocks.h>

#include "PDQcomQRTR.h"

enum {
	kPDQcomQMIRequest = 0,
	kPDQcomQMIResponse = 2,
	kPDQcomQMIIndication = 4,

	kPDQcomQMIHeaderLen = 7,
	kPDQcomQMIResultTlv = 2,
	kPDQcomQMIResultSuccess = 0,
};

// A decoded message. The pointers stay inside the buffer that was parsed.
struct PDQcomQMIMessage {
	uint8_t type;
	uint16_t txn;
	uint16_t msgId;
	const uint8_t *tlvs;
	uint32_t tlvLen;

	static bool parse(const uint8_t *data, uint32_t len, PDQcomQMIMessage *m);
	bool find(uint8_t tlvType, const uint8_t **val, uint32_t *len) const;
	bool getU8(uint8_t tlvType, uint8_t *v) const;
	bool getU16(uint8_t tlvType, uint16_t *v) const;
	bool getU32(uint8_t tlvType, uint32_t *v) const;
	// true when the result tlv says success
	bool succeeded(uint16_t *error) const;
};

// Builds a message in a caller buffer. A string at the top level has no length prefix.
struct PDQcomQMIEncoder {
	uint8_t *buf;
	uint32_t cap;
	uint32_t len;
	bool ok;

	void init(uint8_t *b, uint32_t c);
	void tlv(uint8_t tlvType, const void *val, uint32_t n);
	void u8(uint8_t tlvType, uint8_t v);
	void u16(uint8_t tlvType, uint16_t v);
	void u32(uint8_t tlvType, uint32_t v);
	void string(uint8_t tlvType, const char *s);
	void result(uint16_t result, uint16_t error);
	// Writes the header, returns the message length or 0 when a tlv did not fit.
	uint32_t finish(uint8_t type, uint16_t txn, uint16_t msgId);
};

// One reply or indication to a peer, for a server that owns srcPort.
IOReturn PDQcomQMISend(PDQcomQRTR *qrtr, uint32_t srcPort, uint32_t node, uint32_t port, PDQcomQMIEncoder *e,
    uint8_t type, uint16_t txn, uint16_t msgId);

// One request at a time. A response is matched on the transaction id.
class PDQcomQMIClient : public OSObject {
	OSDeclareDefaultStructors(PDQcomQMIClient)

public:
	typedef void (*IndFn)(void *ctx, const PDQcomQMIMessage *msg);

	// Waits for the service to appear. NULL when it did not, or when no port is free.
	static PDQcomQMIClient *withService(PDQcomQRTR *qrtr, uint32_t service, uint32_t version, uint32_t instance,
	    uint32_t timeoutMs);

	virtual void free(void) APPLE_KEXT_OVERRIDE;

	// The handler runs on the glink poll thread, so it must not block or call request().
	void setIndicationHandler(IndFn fn, void *ctx);
	// Sends the encoded tlvs as a request and waits. resp points into the client and is valid until the next request.
	IOReturn request(uint16_t msgId, PDQcomQMIEncoder *e, uint32_t timeoutMs, PDQcomQMIMessage *resp);
	const PDQcomQRTRServer *server(void) const { return &fServer; }

	void receive(uint32_t node, uint32_t port, const uint8_t *data, uint32_t len);

private:
	enum { kRespMax = 1024 };

	PDQcomQRTR *fQrtr;
	PDQcomQRTRServer fServer;
	uint32_t fPort;
	IOLock *fLock;
	IOLock *fReqLock;
	uint16_t fTxn;
	bool fWaiting;
	bool fRespReady;
	uint16_t fWantTxn;
	uint32_t fRespLen;
	uint8_t fResp[kRespMax];
	IndFn fInd;
	void *fIndCtx;
};

#endif
