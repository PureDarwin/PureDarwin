// PDQcomQRTR.h - qrtr router over glink for the adsp of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The control messages follow github.com/linux-msm/qrtr (BSD-3-Clause) and the x1e80100 observations.
#ifndef PD_QCOM_QRTR_H
#define PD_QCOM_QRTR_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>

class PDQcomGlink;

enum {
	kPDQcomQRTRNodeLocal = 1,
	kPDQcomQRTRNodeBcast = 0xffffffff,
	kPDQcomQRTRPortCtrl = 0xfffffffe,
	// as a lookup filter, matches every version or instance
	kPDQcomQRTRAny = 0,
};

struct PDQcomQRTRServer {
	uint32_t service;
	uint32_t version;
	uint32_t instance;
	uint32_t node;
	uint32_t port;
};

// Packets from the adsp arrive on the glink poll thread. A port callback must not block.
class PDQcomQRTR : public IOService {
	OSDeclareDefaultStructors(PDQcomQRTR)

public:
	typedef void (*PortFn)(void *ctx, uint32_t node, uint32_t port, const uint8_t *data, uint32_t len);

	// a retained service, NULL when it did not appear in time
	static PDQcomQRTR *copy(uint64_t timeoutNs);

	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	// wanted is a fixed port number, or 0 for the next free one
	IOReturn openPort(uint32_t wanted, PortFn fn, void *ctx, uint32_t *port);
	void closePort(uint32_t port);
	// Queues one data packet. The transmit thread sends it once the adsp has room.
	IOReturn send(uint32_t srcPort, uint32_t node, uint32_t port, const void *data, uint32_t len);

	bool findServer(uint32_t service, uint32_t version, uint32_t instance, PDQcomQRTRServer *out);
	bool waitServer(uint32_t service, uint32_t version, uint32_t instance, uint32_t timeoutMs, PDQcomQRTRServer *out);
	// Announces a local server to the adsp, now or when its node says hello.
	IOReturn publish(uint32_t service, uint32_t version, uint32_t instance, uint32_t port);

	void mainThread(void);
	void txThread(void);
	void receive(const uint8_t *data, uint32_t len);

private:
	enum {
		kMaxPorts = 16,
		kMaxServers = 64,
		kMaxLookups = 16,
		kMaxPacket = 1024,
		kHeaderLen = 32,
		kCtrlLen = 20,
		kFirstPort = 0x4010,
	};

	struct Port {
		bool used;
		uint32_t port;
		PortFn fn;
		void *ctx;
	};

	struct Server {
		bool used;
		PDQcomQRTRServer s;
	};

	struct Lookup {
		bool used;
		uint32_t node, port, service, version, instance;
	};

	struct TxItem {
		TxItem *next;
		uint32_t len;
		uint8_t data[1];
	};

	IOLock *fLock;
	PDQcomGlink *fGlink;
	void *volatile fHandle;
	bool fLinkUp;
	bool fHelloSent;
	bool fHelloSeen;
	uint32_t fRemoteNode;
	uint32_t fNextPort;
	unsigned fLogged;

	Port fPorts[kMaxPorts];
	Server fServers[kMaxServers];
	Lookup fLookups[kMaxLookups];
	TxItem *fTxHead;
	TxItem *fTxTail;

	IOReturn sendPacket(uint32_t type, uint32_t srcNode, uint32_t srcPort, uint32_t dstNode, uint32_t dstPort,
	    const void *payload, uint32_t len);
	void sendCtrl(uint32_t cmd, uint32_t dstNode, uint32_t dstPort, const PDQcomQRTRServer *srv);
	void announce(const PDQcomQRTRServer *srv, uint32_t dstNode, uint32_t dstPort);
	void onHello(uint32_t node);
	void onNewServer(const PDQcomQRTRServer *srv);
	void onDelServer(const PDQcomQRTRServer *srv);
	void onBye(uint32_t node);
	void onNewLookup(uint32_t node, uint32_t port, uint32_t service, uint32_t raw);
	bool match(const PDQcomQRTRServer *s, uint32_t service, uint32_t version, uint32_t instance);
	void logServers(void);
};

static inline bool
PDQcomCompatHas(OSData *compat, const char *want)
{
	const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

	for (size_t off = 0; c != NULL && off < compat->getLength(); off += strlen(c + off) + 1) {
		if (strcmp(c + off, want) == 0)
			return true;
	}
	return false;
}

#endif
