// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#include "PDSPIController.h"

#include <IOKit/IOLib.h>

OSDefineMetaClassAndAbstractStructors(PDSPIController, IOService);

bool
PDSPIController::start(IOService *provider)
{
    if (!IOService::start(provider)) {
        return false;
    }
    fLock = IOLockAlloc();
    return fLock != NULL;
}

void
PDSPIController::free(void)
{
    if (fLock != NULL) {
        IOLockFree(fLock);
        fLock = NULL;
    }
    IOService::free();
}

IOReturn
PDSPIController::configure(UInt8 chipSelect, UInt32 frequency, UInt8 mode, UInt8 wordSize, UInt32 selectDelayUs)
{
    if (chipSelect >= kMaxChipSelects || frequency == 0 || mode > 3 || wordSize == 0) {
        return kIOReturnBadArgument;
    }
    IOLockLock(fLock);
    fDevices[chipSelect].frequency = frequency;
    fDevices[chipSelect].selectDelayUs = selectDelayUs;
    fDevices[chipSelect].mode = mode;
    fDevices[chipSelect].wordSize = wordSize;
    fDevices[chipSelect].configured = true;
    IOLockUnlock(fLock);
    return kIOReturnSuccess;
}

IOReturn
PDSPIController::transfer(UInt8 chipSelect, const UInt8 *tx, UInt8 *rx, UInt32 length, IOOptionBits options)
{
    IOReturn ret;

    if (chipSelect >= kMaxChipSelects || length == 0) {
        return kIOReturnBadArgument;
    }
    IOLockLock(fLock);
    if (fDevices[chipSelect].configured) {
        ret = transferLocked(chipSelect, &fDevices[chipSelect], tx, rx, length, options);
    } else {
        ret = kIOReturnNotReady;
    }
    IOLockUnlock(fLock);
    return ret;
}
