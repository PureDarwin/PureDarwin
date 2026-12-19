// PDQcomGlink.h - smp2p and glink over smem for the adsp of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_GLINK_H
#define PD_QCOM_GLINK_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>

class PDQcomSMEMService;

// The adsp reads and writes the same shared memory, so a poll thread owns the receive side.
// Receive callbacks run on that thread with the transport lock held and may call send().
class PDQcomGlink : public IOService {
	OSDeclareDefaultStructors(PDQcomGlink)

public:
	typedef void (*RecvFn)(void *ctx, const uint8_t *data, uint32_t len);

	// a retained service, NULL when it did not appear in time
	static PDQcomGlink *copy(uint64_t timeoutNs);

	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	// Wants the channel name. The channel opens when the adsp offers it, or at once when it
	// already did. A second call for the same name replaces the callback.
	IOReturn open(const char *name, RecvFn fn, void *ctx, void **handle);
	// One message, sent when the adsp has a free receive buffer of that size.
	IOReturn send(void *handle, const void *buf, uint32_t len);
	// true when both sides are open and a send can find a buffer
	bool isReady(void *handle);

	void pollThread(void);

private:
	enum {
		kNameMax = 48,
		kMaxChannels = 16,
		kMaxIntents = 32,
		kMaxListeners = 4,
	};

	struct Intent {
		uint32_t id;
		uint32_t size;
		bool valid;
		bool inUse;
	};

	struct Channel {
		bool used;
		bool wanted;
		bool remoteOpen;
		bool localOpen;
		bool openSent;
		char name[kNameMax];
		uint32_t rcid;
		uint32_t lcid;
		uint32_t nextIntent;
		RecvFn fn[kMaxListeners];
		void *ctx[kMaxListeners];
		Intent remote[kMaxIntents];
		uint8_t *chunk;
		uint32_t chunkCap;
		uint32_t chunkLen;
	};

	IORecursiveLock *fLock;
	IOMemoryMap *fIpccMap;
	volatile uint8_t *fIpcc;
	unsigned fGlinkClient, fGlinkSignal, fSmp2pClient, fSmp2pSignal;

	PDQcomSMEMService *fSmem;
	volatile uint32_t *fSmp2pIn;
	volatile uint32_t *fSmp2pOut;
	uint32_t fSmp2pLast[0x154 / 4];
	bool fSmp2pHaveLast;
	bool fSmp2pNegotiated;
	bool fSsrAck;
	uint32_t fSlaveValue;

	volatile uint32_t *fDesc;
	volatile uint8_t *fTx;
	volatile uint8_t *fRx;
	uint32_t fTxLen, fRxLen, fRxOff;
	bool fGlinkUp;
	uint32_t fRemoteVersion;
	uint32_t fRemoteFeatures;

	Channel fCh[kMaxChannels];

	void ring(unsigned client, unsigned signal);
	bool smp2pInit(void);
	void smp2pPoll(void);
	bool glinkInit(void);
	void glinkPoll(void);

	uint32_t rxPending(void);
	bool rxRead(void *buf, uint32_t n);
	void rxSkip(uint32_t n);
	void rxCommit(void);
	void rxResync(const char *why);
	bool txMsg(const void *a, uint32_t alen, const void *b, uint32_t blen, const void *c, uint32_t clen);
	bool txCmd(uint16_t cmd, uint16_t p1, uint32_t p2);

	Channel *byName(const char *name);
	Channel *byRcid(uint32_t rcid);
	Channel *byLcid(uint32_t lcid);
	Channel *allocChannel(const char *name);
	void addListener(Channel *ch, RecvFn fn, void *ctx);
	bool deliver(Channel *ch, const uint8_t *data, uint32_t len);
	void sendOpen(Channel *ch);

	void onVersion(uint32_t version, uint32_t features);
	void onOpen(uint32_t rcid, uint32_t namelen);
	void onOpenAck(uint32_t lcid);
	void onClose(uint32_t rcid);
	void onIntent(uint32_t rcid, uint32_t count);
	void onIntentReq(uint32_t rcid, uint32_t size);
	void advertiseIntent(Channel *ch, uint32_t size);
	void onData(uint32_t rcid, uint32_t iid, bool cont);
	void onRxDone(uint32_t rcid, uint32_t iid, bool reuse);
};

#endif
