// PDQcomPAS.h - boot the adsp of the x1e80100 through the peripheral authentication service
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_PAS_H
#define PD_QCOM_PAS_H

#include <IOKit/IOService.h>

// The adsp is started once and never stopped, from the firmware the loader puts in memory.
class PDQcomPAS : public IOService {
	OSDeclareDefaultStructors(PDQcomPAS)

public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;

	void bootThread(void);
};

#endif
