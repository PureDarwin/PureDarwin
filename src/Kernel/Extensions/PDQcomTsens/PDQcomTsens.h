// PDQcomTsens.h - on-die temperature sensors of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_TSENS_H
#define PD_QCOM_TSENS_H

#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

class PDQcomTsens : public IOService {
	OSDeclareDefaultStructors(PDQcomTsens)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	void run(void);

private:
	enum {
		kMaxControllers = 4,
		kMaxSensors = 64,
	};

	struct Controller {
		uint32_t phandle;
		IOMemoryMap *map;
		volatile uint32_t *tm;
	};

	struct Sensor {
		char name[32];
		unsigned ctl;
		uint32_t id;
		int32_t critical;
		unsigned hotTicks;
	};

	Controller fCtl[kMaxControllers];
	unsigned fNumCtl;
	Sensor fSensor[kMaxSensors];
	unsigned fNumSensors;

	void findControllers(void);
	void findZones(void);
	bool read(const Sensor *s, int32_t *mc);
};

#endif
