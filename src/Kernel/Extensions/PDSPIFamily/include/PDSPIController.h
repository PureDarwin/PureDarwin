// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#ifndef PD_SPI_CONTROLLER_H
#define PD_SPI_CONTROLLER_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>

#include "PDSPI.h"

enum {
    kPDSPIKeepSelected = 1u << 0,
};

class PDSPIController : public IOService {
    OSDeclareAbstractStructors(PDSPIController);

public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;

    IOReturn configure(UInt8 chipSelect, UInt32 frequency, UInt8 mode, UInt8 wordSize, UInt32 selectDelayUs);
    IOReturn transfer(UInt8 chipSelect, const UInt8 *tx, UInt8 *rx, UInt32 length, IOOptionBits options = 0);

protected:
    struct Device {
        UInt32 frequency;
        UInt32 selectDelayUs;
        UInt8 mode;
        UInt8 wordSize;
        bool configured;
    };

    virtual IOReturn transferLocked(UInt8 chipSelect, const Device *device, const UInt8 *tx, UInt8 *rx,
                                    UInt32 length, IOOptionBits options) = 0;

private:
    enum { kMaxChipSelects = 4 };

    IOLock *fLock;
    Device fDevices[kMaxChipSelects];
};

#endif
