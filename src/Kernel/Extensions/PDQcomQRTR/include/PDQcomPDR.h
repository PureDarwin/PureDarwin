// PDQcomPDR.h - protection domain locator and notifier client for the adsp of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The locator messages follow github.com/linux-msm/pd-mapper (BSD-3-Clause) and the x1e80100 observations.
#ifndef PD_QCOM_PDR_H
#define PD_QCOM_PDR_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>

#include "PDQcomQMI.h"

// Answers the domain list queries of the adsp and watches its protection domains. A domain that is up
// is published as the IOResource "PDQcomPD-<last part of the name>", for example PDQcomPD-charger_pd.
class PDQcomPDR : public IOService {
	OSDeclareDefaultStructors(PDQcomPDR)

public:
	struct Domain {
		PDQcomPDR *pdr;
		const char *name;
		char resource[48];
		uint32_t instance;
		PDQcomQMIClient *client;
		// the indication handler sets these under fLock
		bool pending;
		uint32_t state;
		uint16_t txn;
		bool published;
	};

	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	void worker(void);
	void locatorReceive(uint32_t node, uint32_t port, const uint8_t *data, uint32_t len);
	void indication(Domain *d, uint32_t state, uint16_t txn);

private:
	enum {
		kMaxMaps = 16,
		kMaxDomains = 2,
		kNameMax = 64,
	};

	struct Map {
		char service[kNameMax];
		char domain[kNameMax];
		uint32_t instance;
	};

	IOLock *fLock;
	PDQcomQRTR *fQrtr;
	uint32_t fLocatorPort;
	Map fMaps[kMaxMaps];
	unsigned fMapCount;
	Domain fDomains[kMaxDomains];

	bool loadMap(const char *file);
	void parseMap(const char *text, uint32_t len, const char *file);
	void getDomainList(uint32_t node, uint32_t port, const PDQcomQMIMessage *m);
	bool registerDomain(Domain *d);
	void handleState(Domain *d, uint32_t state, uint16_t txn, bool ack);
};

#endif
