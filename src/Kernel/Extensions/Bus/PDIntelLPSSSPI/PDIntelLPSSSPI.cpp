// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#include "PDIntelLPSSSPI.h"

#include <IOKit/IOLib.h>

OSDefineMetaClassAndStructors(PDIntelLPSSSPI, PDSPIController);

enum {
    kSSCR0 = 0x00,
    kSSCR1 = 0x04,
    kSSSR = 0x08,
    kSSDR = 0x10,
    kPrivClock = 0x200,
    kPrivResets = 0x204,
    kPrivChipSelect = 0x224,
    kPrivCapabilities = 0x2fc,
};

enum {
    kSSCR0Enable = 1u << 7,
    kSSCR1ClockPolarity = 1u << 3,
    kSSCR1ClockPhase = 1u << 4,
    kSSSRTxNotFull = 1u << 2,
    kSSSRRxNotEmpty = 1u << 3,
    kClockEnable = 1u << 0,
    kClockM1N1 = (1u << 1) | (1u << 16),
    kClockUpdate = 1u << 31,
    kResetsReleased = 0x7,
    kChipSelectSoftware = 1u << 0,
    kChipSelectHigh = 1u << 1,
};

static const UInt32 kInputClockHz = 100000000;
static const UInt32 kFifoDepth = 16;
static const UInt32 kStallTimeoutUs = 10000;

bool
PDIntelLPSSSPI::start(IOService *provider)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);

    if (pci == NULL || !PDSPIController::start(provider)) {
        return false;
    }
    wakeToD0(pci);
    pci->setMemoryEnable(true);
    fMap = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0, kIOMapInhibitCache);
    if (fMap == NULL) {
        IOLog("IntelLPSSSPI: %s has no register window\n", pci->getName());
        return false;
    }
    fRegs = (volatile UInt8 *)fMap->getVirtualAddress();

    UInt8 device = pci->getDeviceNumber();
    UInt8 function = pci->getFunctionNumber();
    IOLog("IntelLPSSSPI: 0:%u.%u capabilities 0x%08x clock 0x%08x resets 0x%08x chip select 0x%08x "
          "sscr0 0x%08x sscr1 0x%08x sssr 0x%08x\n",
          device, function, rd(kPrivCapabilities), rd(kPrivClock), rd(kPrivResets), rd(kPrivChipSelect),
          rd(kSSCR0), rd(kSSCR1), rd(kSSSR));

    wr(kPrivResets, kResetsReleased);
    if (!(rd(kPrivClock) & kClockEnable)) {
        wr(kPrivClock, kClockEnable | kClockM1N1 | kClockUpdate);
        IOLog("IntelLPSSSPI: 0:%u.%u clock was off, now 0x%08x\n", device, function, rd(kPrivClock));
    }
    wr(kSSCR0, 0);
    wr(kSSCR1, 0);
    select(false);

    setProperty(kPDSPIControllerADR, ((UInt32)device << 16) | function, 32);
    registerService();
    return true;
}

void
PDIntelLPSSSPI::stop(IOService *provider)
{
    if (fRegs != NULL) {
        select(false);
        wr(kSSCR0, 0);
    }
    PDSPIController::stop(provider);
}

void
PDIntelLPSSSPI::free(void)
{
    OSSafeReleaseNULL(fMap);
    PDSPIController::free();
}

void
PDIntelLPSSSPI::wakeToD0(IOPCIDevice *pci)
{
    UInt8 pm = 0;

    if (!pci->findPCICapability(kIOPCIPowerManagementCapability, &pm) || pm == 0) {
        return;
    }
    UInt8 pmcsrOffset = (UInt8)(pm + 4);
    UInt16 pmcsr = pci->configRead16(pmcsrOffset);
    if ((pmcsr & kPCIPMCSPowerStateMask) == kPCIPMCSPowerStateD0) {
        return;
    }
    IOLog("IntelLPSSSPI: in D%u (PMCSR 0x%04x), moving it to D0\n", pmcsr & kPCIPMCSPowerStateMask, pmcsr);
    pci->configWrite16(pmcsrOffset, (UInt16)(pmcsr & ~(kPCIPMCSPowerStateMask | kPCIPMCSPMEStatus)));
    IOSleep(10);
}

void
PDIntelLPSSSPI::setup(const Device *device)
{
    UInt32 divider = (kInputClockHz + device->frequency - 1) / device->frequency;
    UInt32 sscr1 = 0;

    if (divider > 4096) {
        divider = 4096;
    }
    if (device->mode & 2) {
        sscr1 |= kSSCR1ClockPolarity;
    }
    if (device->mode & 1) {
        sscr1 |= kSSCR1ClockPhase;
    }
    wr(kSSCR0, 0);
    wr(kSSCR1, sscr1);
    wr(kSSCR0, ((divider - 1) << 8) | (device->wordSize - 1u) | kSSCR0Enable);
    fActive = *device;
    fHaveActive = true;
    IOLog("IntelLPSSSPI: %u Hz asked, divider %u, mode %u, sscr0 0x%08x sscr1 0x%08x\n",
          device->frequency, divider, device->mode, rd(kSSCR0), rd(kSSCR1));
}

void
PDIntelLPSSSPI::select(bool on)
{
    wr(kPrivChipSelect, kChipSelectSoftware | (on ? 0 : kChipSelectHigh));
    fSelected = on;
}

IOReturn
PDIntelLPSSSPI::transferLocked(UInt8 chipSelect, const Device *device, const UInt8 *tx, UInt8 *rx,
                                UInt32 length, IOOptionBits options)
{
    UInt32 sent = 0;
    UInt32 received = 0;
    UInt32 stalledUs = 0;

    if (chipSelect != 0 || device->wordSize != 8) {
        return kIOReturnUnsupported;
    }
    if (!fHaveActive || fActive.frequency != device->frequency || fActive.mode != device->mode) {
        setup(device);
    }
    while (rd(kSSSR) & kSSSRRxNotEmpty) {
        (void)rd(kSSDR);
    }
    if (!fSelected) {
        select(true);
        IODelay(device->selectDelayUs);
    }

    while (received < length) {
        UInt32 status = rd(kSSSR);
        if (status & kSSSRRxNotEmpty) {
            UInt8 byte = (UInt8)rd(kSSDR);
            if (rx != NULL) {
                rx[received] = byte;
            }
            received++;
            stalledUs = 0;
        } else if (sent < length && sent - received < kFifoDepth && (status & kSSSRTxNotFull)) {
            wr(kSSDR, tx != NULL ? tx[sent] : 0);
            sent++;
            stalledUs = 0;
        } else if (stalledUs++ < kStallTimeoutUs) {
            IODelay(1);
        } else {
            select(false);
            IOLog("IntelLPSSSPI: transfer stalled after %u of %u bytes, sssr 0x%08x\n", received, length, status);
            return kIOReturnTimeout;
        }
    }

    if (!(options & kPDSPIKeepSelected)) {
        select(false);
    }
    return kIOReturnSuccess;
}
