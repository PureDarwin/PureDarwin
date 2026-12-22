// PDQcomSPMI.h - spmi pmic arbiter and pmic adc of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_SPMI_H
#define PD_QCOM_SPMI_H

#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

static inline bool
pdCompatHas(OSData *compat, const char *want)
{
	const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

	for (size_t off = 0; c != NULL && off < compat->getLength(); off += strlen(c + off) + 1) {
		if (strcmp(c + off, want) == 0)
			return true;
	}
	return false;
}

class PDQcomSPMI : public IOService {
	OSDeclareDefaultStructors(PDQcomSPMI)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;
	IOReturn callPlatformFunction(const OSSymbol *function, bool wait,
	    void *param1, void *param2, void *param3, void *param4) override;

	IOReturn read(uint8_t sid, uint16_t addr, void *buf, size_t len);
	IOReturn write(uint8_t sid, uint16_t addr, const void *buf, size_t len);

	void run(void);

private:
	enum {
		kRegCore,
		kRegChnls,
		kRegObsrvr,
		kRegCnfg,
		kRegCount,
		kMaxPeriph = 1024,
		kMaxPpid = 4096,
		kMaxAdcChannels = 32,
	};

	struct AdcChannel {
		char label[32];
		uint16_t reg;
		uint8_t settle;
		bool ratiometric;
		uint32_t preNum;
		uint32_t preDen;
	};

	IOMemoryMap *fMap[kRegCount];
	volatile uint8_t *fReg[kRegCount];
	uint32_t fEe;
	uint32_t fChanStride;
	uint32_t fObsvEeStride;
	uint32_t fObsvApidStride;
	uint32_t fApidMap;
	uint32_t fOwnership;
	uint32_t fNumPeriph;
	uint16_t fPpidToApid[kMaxPpid];
	uint8_t fWriteEe[kMaxPeriph];
	IOLock *fLock;

	AdcChannel fAdc[kMaxAdcChannels];
	unsigned fNumAdc;
	uint16_t fAdcBase;

	bool attachArbiter(void);
	void findAdc(void);
	int doneWait(bool set);
	bool adcRead(const AdcChannel *c, uint16_t *raw);
};

#endif
