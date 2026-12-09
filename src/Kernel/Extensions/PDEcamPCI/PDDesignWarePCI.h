// Copyright (c) 2026 TheNightmanCodeth, SPDX-License-Identifier: MIT
#ifndef _PDDESIGNWAREPCI_H
#define _PDDESIGNWAREPCI_H

#include "PDEcamPCI.h"

class PDDesignWareMSI;

// a DesignWare root port. The port's own config space is its dbi and the one device below it
// answers in the config window, both found by reg-names (else reg 0 and 1). Interrupt routing
// and windows are PDEcamPCI's.
// A host whose node has puredarwin,dma32 (RAM below 4GiB the loader set aside) gets the
// controller's msi (iMSI, targeted at the blocks first page) and hands the rest of the block to
// the device below, through PDAllocateDMA32 and PDFreeDMA32
class PDDesignWarePCI : public PDEcamPCI
{
    OSDeclareDefaultStructors(PDDesignWarePCI)

    IOMemoryMap *dbiMap;
    volatile UInt8 *dbiBase;
    IOByteCount dbiLength;
    UInt8 expressCap;
    // the loader's block below 4GiB, mapped, and which granules of it are taken
    IODeviceMemory *dma32;
    IOMemoryMap *dma32Map;
    IOLock *dma32Lock;
    UInt32 *dma32Used;
    UInt32 dma32Granules;
    UInt32 dma32Free;
    // the controllers msi block
    UInt64 msiAddress;
    PDDesignWareMSI *msi;
    IOSimpleLock *msiLock;

    bool linkUp(void) const;
    void logFirmwareState(void);
    bool initDMA32(IOService *provider);
    void testDMA32(const char *name);
    void initMSI(IOService *provider);
    void handleMSI(void *refCon, IOService *nub, int source);
    IOReturn allocateDMA32(IOByteCount length, IOByteCount align, UInt64 *physical, void **address);
    IOReturn freeDMA32(UInt64 physical, IOByteCount length);

protected:
    bool mapConfigSpace(IOService *provider) APPLE_KEXT_OVERRIDE;
    volatile UInt8 *configAddress(IOPCIAddressSpace space, UInt8 offset) const APPLE_KEXT_OVERRIDE;

public:
    IOReturn callPlatformFunction(const OSSymbol *functionName, bool waitForFunction,
                                  void *param1, void *param2,
                                  void *param3, void *param4) APPLE_KEXT_OVERRIDE;
    void free(void) APPLE_KEXT_OVERRIDE;
};

#endif
