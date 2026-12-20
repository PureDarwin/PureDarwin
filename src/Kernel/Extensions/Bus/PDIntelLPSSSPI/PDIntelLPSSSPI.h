// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#ifndef PD_INTEL_LPSS_SPI_H
#define PD_INTEL_LPSS_SPI_H

#include <IOKit/pci/IOPCIDevice.h>

#include "PDSPIController.h"

class PDIntelLPSSSPI : public PDSPIController {
    OSDeclareDefaultStructors(PDIntelLPSSSPI);

public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;

protected:
    virtual IOReturn transferLocked(UInt8 chipSelect, const Device *device, const UInt8 *tx, UInt8 *rx,
                                    UInt32 length, IOOptionBits options) APPLE_KEXT_OVERRIDE;

private:
    UInt32 rd(UInt32 off) const { return *(volatile UInt32 *)(fRegs + off); }
    void wr(UInt32 off, UInt32 v) { *(volatile UInt32 *)(fRegs + off) = v; }
    void wakeToD0(IOPCIDevice *pci);
    void setup(const Device *device);
    void select(bool on);

    IOMemoryMap *fMap;
    volatile UInt8 *fRegs;
    Device fActive;
    bool fHaveActive;
    bool fSelected;
};

#endif
