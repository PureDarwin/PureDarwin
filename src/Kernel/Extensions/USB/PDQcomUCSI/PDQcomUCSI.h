// PDQcomUCSI.h - usb-c connector state over ucsi and glink for the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_UCSI_H
#define PD_QCOM_UCSI_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>

class PDQcomGlink;

class PDQcomUCSI : public IOService {
	OSDeclareDefaultStructors(PDQcomUCSI)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	void worker(void);
	void receive(const uint8_t *data, uint32_t len);

private:
	enum {
		kBlockLen = 52,
		kMsgInLen = 16,
		kMaxConnectors = 8,
	};

	PDQcomGlink *fGlink;
	void *fHandle;
	IOLock *fLock;

	// all of these are under fLock
	bool fExpecting;
	uint32_t fExpectOp;
	bool fRespReady;
	uint8_t fBlock[kBlockLen];
	uint32_t fCci;
	uint32_t fCciSeq;
	uint32_t fChanged;

	unsigned fNumConnectors;
	uint32_t fLastCci;
	OSArray *fPorts;

	bool request(uint32_t op, const void *payload, uint32_t plen);
	bool readBlock(uint32_t *cci, uint8_t *msgIn);
	bool waitCci(uint32_t seq, uint32_t bits, bool needData, uint32_t *cci);
	bool command(uint64_t control, uint8_t *msgIn, uint8_t ack);
	void updateConnector(unsigned conn, uint8_t ack);
};

#endif
