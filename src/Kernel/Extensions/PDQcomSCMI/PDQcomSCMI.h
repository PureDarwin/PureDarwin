// PDQcomSCMI.h - cpu frequency control over scmi and the cpucp mailbox of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_SCMI_H
#define PD_QCOM_SCMI_H

#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

class PDQcomSCMI : public IOService {
	OSDeclareDefaultStructors(PDQcomSCMI)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	void run(void);

private:
	enum {
		kMaxDomains = 3,
		kMaxLevels = 16,
		kMaxCpus = 12,
		kCpusPerDomain = 4,
		kWindow = 4,
	};

	struct Domain {
		uint32_t nLevels;
		uint32_t freq[kMaxLevels];
		uint64_t getAddr;
		uint64_t setAddr;
		volatile uint32_t *get;
		volatile uint32_t *set;
		int cur;
		int cap;
		unsigned coolTicks;
		uint64_t timeNs[kMaxLevels];
	};

	struct Sample {
		uint64_t ns;
		uint32_t busy[kMaxCpus];
		uint32_t total[kMaxCpus];
	};

	IOMemoryMap *fMaps[3];
	volatile uint8_t *fRx;
	volatile uint8_t *fTx;
	volatile uint8_t *fShmem;
	uint64_t fRxBase;
	uint64_t fTxBase;
	uint32_t fChannel;
	uint32_t fToken;
	uint32_t fNumDomains;
	Domain fDom[kMaxDomains];
	IOService *fTsens;
	int32_t fHotMc;

	volatile uint8_t *map(uint64_t phys, uint64_t size, unsigned slot);
	void locate(void);
	bool command(uint32_t proto, uint32_t msg, const uint32_t *in, uint32_t nIn, uint32_t *out, uint32_t nOut);
	bool discover(void);
	void useCaptured(void);
	volatile uint32_t *fast(uint64_t phys);
	void sample(Sample *s);
	void setLevel(unsigned d, int level);
	void summary(void);
	void thermal(void);
};

#endif
