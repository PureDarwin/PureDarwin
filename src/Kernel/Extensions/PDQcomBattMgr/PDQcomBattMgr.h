// PDQcomBattMgr.h - battery and power source over glink for the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_BATTMGR_H
#define PD_QCOM_BATTMGR_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>

class PDQcomGlink;

struct PDBattInfo {
	uint32_t design;	// mWh
	uint32_t full;		// mWh
	uint32_t cycles;
	uint32_t date;		// year << 16 | month << 8 | day, 0 when unknown
	char model[33];
	char serial[33];
	char manufacturer[33];
};

struct PDBattStatus {
	uint32_t state;		// bit 0 discharging, bit 1 charging, bit 2 critical
	uint32_t energy;	// mWh
	int32_t rate;		// mW, negative when discharging
	uint32_t mv;
	uint32_t power;		// bit 0 external power
	uint32_t source;
	uint32_t temp;		// 0.01 degree C
};

class PDQcomBattMgrSource : public IOPMPowerSource {
	OSDeclareDefaultStructors(PDQcomBattMgrSource)

public:
	void setPresent(bool present);
	void publishInfo(const PDBattInfo *info);
	void publishStatus(const PDBattInfo *info, const PDBattStatus *st);
	void setNumber(const char *key, uint64_t value);
	void setBool(const char *key, bool value);
	void setString(const char *key, const char *value);
	void commit(void);
};

class PDQcomBattMgr : public IOService {
	OSDeclareDefaultStructors(PDQcomBattMgr)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	void worker(void);
	void receive(const uint8_t *data, uint32_t len);

private:
	enum { kRespMax = 1024 };

	PDQcomGlink *fGlink;
	void *fHandle;
	IOLock *fLock;
	PDQcomBattMgrSource *fSource;

	// all of these are under fLock
	bool fWantInfo;
	bool fWantStatus;
	bool fExpecting;
	uint32_t fExpectOp;
	bool fRespReady;
	uint32_t fRespLen;
	uint8_t fResp[kRespMax];

	PDBattInfo fInfo;
	bool fHaveInfo;
	PDBattStatus fLast;
	bool fHaveLast;
	bool fPublished;
	unsigned fTimeouts;

	bool request(uint32_t type, uint32_t op, const void *payload, uint32_t plen, uint32_t timeoutMs);
	bool readInfo(void);
	bool readStatus(void);
	void logStatus(const PDBattStatus *st);
};

#endif
