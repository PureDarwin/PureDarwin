// SPDX-License-Identifier: (MPL-2.0 OR BSD-2-Clause) AND ISC
// Copyright (c) 2026 nyg
//
// This file follows OpenBSD's bwfm driver closely and keeps its notice:
//
// Copyright (c) 2010-2016 Broadcom Corporation
// Copyright (c) 2016,2017 Patrick Wildt <patrick@blueri.se>
//
// Permission to use, copy, modify, and/or distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

#include "PDBroadcomFullMAC.h"

#include <IOKit/IOLib.h>
#include <libkern/OSByteOrder.h>
#include <sys/random.h>

#include "BroadcomProtocol.h"

static const UInt32 kNoWindow = 0xffffffff;
static const UInt16 kRestoredConfig[] = {
    0x004, 0x04c, 0x058, 0x05c, 0x060, 0x064, 0x0dc, 0x228, 0x248, 0x4e0, 0x4f4,
};

UInt32 PDBroadcomFullMAC::config32(UInt32 offset)
{
    return fPCI->configRead32(offset);
}

void PDBroadcomFullMAC::setConfig32(UInt32 offset, UInt32 value)
{
    fPCI->configWrite32(offset, value);
}

void PDBroadcomFullMAC::setWindow(UInt32 base)
{
    if (fWindow == base)
        return;
    setConfig32(kBcmPCIWindow, base);
    if (config32(kBcmPCIWindow) != base)
        setConfig32(kBcmPCIWindow, base);
    fWindow = base;
}

UInt32 PDBroadcomFullMAC::backplaneRead(UInt32 address)
{
    setWindow(address & ~(UInt32)(kBcmPCIWindowSize - 1));
    return OSSwapLittleToHostInt32(*(volatile UInt32 *)(fRegisters + (address & (kBcmPCIWindowSize - 1))));
}

void PDBroadcomFullMAC::backplaneWrite(UInt32 address, UInt32 value)
{
    setWindow(address & ~(UInt32)(kBcmPCIWindowSize - 1));
    *(volatile UInt32 *)(fRegisters + (address & (kBcmPCIWindowSize - 1))) = OSSwapHostToLittleInt32(value);
}

UInt32 PDBroadcomFullMAC::pcieRead(UInt32 offset)
{
    setWindow(fPCIe2Base);
    return OSSwapLittleToHostInt32(*(volatile UInt32 *)(fRegisters + offset));
}

void PDBroadcomFullMAC::pcieWrite(UInt32 offset, UInt32 value)
{
    setWindow(fPCIe2Base);
    *(volatile UInt32 *)(fRegisters + offset) = OSSwapHostToLittleInt32(value);
}

UInt32 PDBroadcomFullMAC::tcmRead32(UInt32 offset)
{
    if ((size_t)offset + 4 > fTCMSize)
        return 0xffffffff;
    return OSSwapLittleToHostInt32(*(volatile UInt32 *)(fTCM + offset));
}

UInt16 PDBroadcomFullMAC::tcmRead16(UInt32 offset)
{
    if ((size_t)offset + 2 > fTCMSize)
        return 0xffff;
    return OSSwapLittleToHostInt16(*(volatile UInt16 *)(fTCM + offset));
}

void PDBroadcomFullMAC::tcmWrite32(UInt32 offset, UInt32 value)
{
    if ((size_t)offset + 4 <= fTCMSize)
        *(volatile UInt32 *)(fTCM + offset) = OSSwapHostToLittleInt32(value);
}

void PDBroadcomFullMAC::tcmWrite16(UInt32 offset, UInt16 value)
{
    if ((size_t)offset + 2 <= fTCMSize)
        *(volatile UInt16 *)(fTCM + offset) = OSSwapHostToLittleInt16(value);
}

void PDBroadcomFullMAC::tcmWriteBytes(UInt32 offset, const UInt8 *bytes, size_t length)
{
    size_t i = 0;

    if ((size_t)offset + length > fTCMSize)
        return;
    for (; i + 4 <= length; i += 4) {
        UInt32 word;

        memcpy(&word, bytes + i, 4);
        *(volatile UInt32 *)(fTCM + offset + i) = word;
    }
    for (; i < length; i++)
        *(volatile UInt8 *)(fTCM + offset + i) = bytes[i];
}

bool PDBroadcomFullMAC::coreAddresses(UInt32 *erom, UInt32 *base, UInt32 *wrapper)
{
    UInt32 value = backplaneRead(*erom);
    UInt32 kind = value & kBcmDescMask;
    UInt32 wrapperType;

    *base = 0;
    *wrapper = 0;
    if (kind == kBcmDescMasterPort) {
        wrapperType = kBcmSlaveTypeMasterWrapper;
        *erom += 4;
    } else if ((kind & ~(UInt32)kBcmDescAddress64) == kBcmDescAddress) {
        wrapperType = kBcmSlaveTypeSlaveWrapper;
    } else {
        return false;
    }

    for (int guard = 0; guard < 256 && (*base == 0 || *wrapper == 0); guard++) {
        value = backplaneRead(*erom);
        kind = value & kBcmDescMask;
        if (kind == kBcmDescComponent)
            return true;
        if (kind == kBcmDescEnd)
            return false;
        *erom += 4;
        if ((kind & ~(UInt32)kBcmDescAddress64) != kBcmDescAddress)
            continue;
        if (kind & kBcmDescAddress64)
            *erom += 4;

        UInt32 sizeType = (value >> 4) & 0x3;
        if (sizeType == kBcmSlaveSizeDescriptor) {
            UInt32 size = backplaneRead(*erom);
            *erom += (size & kBcmDescAddress64) ? 8 : 4;
            continue;
        }
        if (sizeType != kBcmSlaveSize4K && sizeType != kBcmSlaveSize8K)
            continue;

        UInt32 slaveType = (value >> 6) & 0x3;
        if (*base == 0 && slaveType == kBcmSlaveTypeSlave)
            *base = value & 0xfffff000;
        if (*wrapper == 0 && slaveType == wrapperType)
            *wrapper = value & 0xfffff000;
    }
    return true;
}

bool PDBroadcomFullMAC::scanCores(void)
{
    UInt32 id = backplaneRead(kBcmChipBase + kBcmChipID);
    UInt32 erom;

    fChip = id & 0xffff;
    fChipRevision = (id >> 16) & 0xf;
    if (((id >> 28) & 0xf) != kBcmChipTypeAI) {
        IOLog("PDBroadcomFullMAC: chip %u is not an AI backplane (id 0x%08x)\n", fChip, id);
        return false;
    }

    erom = backplaneRead(kBcmChipBase + kBcmChipEromPointer);
    fCoreCount = 0;
    for (int guard = 0; guard < 1024; guard++) {
        UInt32 first = backplaneRead(erom);
        UInt32 second, base, wrapper;

        erom += 4;
        if ((first & kBcmDescMask) == kBcmDescEnd)
            break;
        if ((first & kBcmDescMask) != kBcmDescComponent)
            continue;
        second = backplaneRead(erom);
        erom += 4;
        if ((second & kBcmDescMask) != kBcmDescComponent) {
            IOLog("PDBroadcomFullMAC: broken core table at 0x%08x\n", erom - 4);
            return false;
        }

        UInt16 core = (first >> 8) & 0xfff;
        UInt32 wrappers = ((second >> 14) & 0x1f) + ((second >> 19) & 0x1f);
        if (wrappers == 0 && core != kBcmCorePMU && core != kBcmCoreGCI)
            continue;
        if (!coreAddresses(&erom, &base, &wrapper))
            continue;
        if (fCoreCount < kMaxCores) {
            fCores[fCoreCount].id = core;
            fCores[fCoreCount].revision = (UInt16)(second >> 24);
            fCores[fCoreCount].base = base;
            fCores[fCoreCount].wrapper = wrapper;
            fCoreCount++;
        }
    }
    return fCoreCount > 0;
}

const PDBroadcomFullMAC::Core *PDBroadcomFullMAC::findCore(UInt16 id, int index) const
{
    for (UInt32 i = 0; i < fCoreCount; i++) {
        if (fCores[i].id == id && index-- == 0)
            return &fCores[i];
    }
    return NULL;
}

void PDBroadcomFullMAC::disableCore(const Core *core, UInt32 preReset, UInt32 reset)
{
    UInt32 wrapper = core->wrapper;

    if (!(backplaneRead(wrapper + kBcmWrapResetControl) & kBcmResetControlInReset)) {
        backplaneWrite(wrapper + kBcmWrapIOControl, preReset | kBcmIOControlForceGatedClock | kBcmIOControlClock);
        backplaneRead(wrapper + kBcmWrapIOControl);
        backplaneWrite(wrapper + kBcmWrapResetControl, kBcmResetControlInReset);
        IODelay(20);
        for (int i = 0; i < 300 && backplaneRead(wrapper + kBcmWrapResetControl) != kBcmResetControlInReset; i++)
            IODelay(10);
    }
    backplaneWrite(wrapper + kBcmWrapIOControl, reset | kBcmIOControlForceGatedClock | kBcmIOControlClock);
    backplaneRead(wrapper + kBcmWrapIOControl);
}

void PDBroadcomFullMAC::resetCore(const Core *core, UInt32 preReset, UInt32 reset, UInt32 postReset)
{
    UInt32 wrapper = core->wrapper;
    int i;

    disableCore(core, preReset, reset);
    for (i = 0; i < 50; i++) {
        if (!(backplaneRead(wrapper + kBcmWrapResetControl) & kBcmResetControlInReset))
            break;
        backplaneWrite(wrapper + kBcmWrapResetControl, 0);
        IODelay(60);
    }
    if (i == 50)
        IOLog("PDBroadcomFullMAC: core 0x%03x stays in reset\n", core->id);
    backplaneWrite(wrapper + kBcmWrapIOControl, postReset | kBcmIOControlClock);
    backplaneRead(wrapper + kBcmWrapIOControl);
}

void PDBroadcomFullMAC::haltProcessor(void)
{
    const Core *cr4 = findCore(kBcmCoreARMCR4);
    const Core *d11;

    if (cr4 == NULL)
        return;
    UInt32 control = backplaneRead(cr4->wrapper + kBcmWrapIOControl);
    resetCore(cr4, control & kBcmIOControlCPUHalt, kBcmIOControlCPUHalt, kBcmIOControlCPUHalt);
    for (int i = 0; (d11 = findCore(kBcmCore80211, i)) != NULL; i++)
        disableCore(d11, kBcmIOControlPhyReset | kBcmIOControlPhyClockEnable, kBcmIOControlPhyClockEnable);
}

void PDBroadcomFullMAC::resetBus(void)
{
    const Core *chipcommon = findCore(kBcmCoreChipCommon);
    UInt32 link = config32(kBcmPCILinkControl);

    setConfig32(kBcmPCILinkControl, link & ~(UInt32)kBcmPCILinkControlASPM);
    backplaneWrite(chipcommon->base + kBcmChipWatchdog, 4);
    IOSleep(100);
    fWindow = kNoWindow;
    setConfig32(kBcmPCILinkControl, link);

    for (size_t i = 0; i < sizeof(kRestoredConfig) / sizeof(kRestoredConfig[0]); i++) {
        pcieWrite(kBcmPCIe2ConfigAddress, kRestoredConfig[i]);
        UInt32 value = pcieRead(kBcmPCIe2ConfigData);
        pcieWrite(kBcmPCIe2ConfigData, value);
    }
    UInt32 pending = pcieRead(kBcmPCIe2MailboxInt);
    if (pending != 0xffffffff)
        pcieWrite(kBcmPCIe2MailboxInt, pending);
}

bool PDBroadcomFullMAC::attachChip(void)
{
    const Core *cr4, *pcie2, *chipcommon;

    fWindow = kNoWindow;
    if (!scanCores())
        return false;
    cr4 = findCore(kBcmCoreARMCR4);
    pcie2 = findCore(kBcmCorePCIe2);
    chipcommon = findCore(kBcmCoreChipCommon);
    IOLog("PDBroadcomFullMAC: chip %u revision %u, %u cores\n", fChip, fChipRevision, fCoreCount);
    if (fDebug != 0) {
        for (UInt32 i = 0; i < fCoreCount; i++)
            IOLog("PDBroadcomFullMAC: core 0x%03x rev %u base 0x%08x wrapper 0x%08x\n", fCores[i].id,
                fCores[i].revision, fCores[i].base, fCores[i].wrapper);
    }
    if (fChip != kBcmChip43602 || cr4 == NULL || pcie2 == NULL || chipcommon == NULL) {
        IOLog("PDBroadcomFullMAC: only the BCM43602 with an ARM CR4 is handled\n");
        return false;
    }
    fPCIe2Base = pcie2->base;

    haltProcessor();
    resetBus();
    haltProcessor();

    UInt32 capabilities = backplaneRead(cr4->base + kBcmCR4Capabilities);
    UInt32 banks = (capabilities & 0xf) + ((capabilities >> 4) & 0xf);
    fRamSize = 0;
    for (UInt32 i = 0; i < banks; i++) {
        backplaneWrite(cr4->base + kBcmCR4BankIndex, i);
        UInt32 info = backplaneRead(cr4->base + kBcmCR4BankInfo);
        fRamSize += ((info & 0x7f) + 1) * ((info & 0x200) ? 1024 : 8192);
    }
    fRamBase = kBcmRamBase43602;
    IOLog("PDBroadcomFullMAC: %u RAM banks, %u bytes at 0x%x\n", banks, fRamSize, fRamBase);

    pcieWrite(kBcmPCIe2ConfigAddress, 0x4e0);
    UInt32 value = pcieRead(kBcmPCIe2ConfigData);
    pcieWrite(kBcmPCIe2ConfigData, value);
    return fRamSize != 0;
}

bool PDBroadcomFullMAC::downloadFirmware(const UInt8 *firmware, size_t firmwareSize, const UInt8 *nvram,
    size_t nvramLength)
{
    const Core *cr4 = findCore(kBcmCoreARMCR4);
    const Core *memory = findCore(kBcmCoreInternalMemory);
    UInt32 end = fRamBase + fRamSize;
    UInt32 reset, before, shared = 0;

    if ((size_t)end > fTCMSize || firmwareSize < 4 || firmwareSize + nvramLength + 8 + kBcmSeedLength > fRamSize) {
        IOLog("PDBroadcomFullMAC: firmware of %lu bytes does not fit RAM of %u bytes in a TCM of %lu bytes\n",
            (unsigned long)firmwareSize, fRamSize, (unsigned long)fTCMSize);
        return false;
    }

    backplaneWrite(cr4->base + kBcmCR4BankIndex, 5);
    backplaneWrite(cr4->base + kBcmCR4BankPDA, 0);
    backplaneWrite(cr4->base + kBcmCR4BankIndex, 7);
    backplaneWrite(cr4->base + kBcmCR4BankPDA, 0);

    tcmWriteBytes(fRamBase, firmware, firmwareSize);
    tcmWrite32(end - 4, 0);
    if (nvram != NULL && nvramLength != 0) {
        UInt32 nvramAt = end - (UInt32)nvramLength;
        UInt8 seed[kBcmSeedLength];

        tcmWriteBytes(nvramAt, nvram, nvramLength);
        tcmWrite32(nvramAt - 8, kBcmSeedLength);
        tcmWrite32(nvramAt - 4, kBcmSeedMagic);
        read_random(seed, sizeof(seed));
        tcmWriteBytes(nvramAt - 8 - kBcmSeedLength, seed, sizeof(seed));
    }
    before = tcmRead32(end - 4);

    if (memory != NULL)
        resetCore(memory, 0, 0, 0);
    memcpy(&reset, firmware, 4);
    tcmWrite32(0, OSSwapLittleToHostInt32(reset));
    resetCore(cr4, kBcmIOControlCPUHalt, 0, 0);

    for (int i = 0; i < 100; i++) {
        IOSleep(50);
        shared = tcmRead32(end - 4);
        if (shared != before)
            break;
    }
    if (shared == before) {
        IOLog("PDBroadcomFullMAC: the firmware did not start\n");
        return false;
    }
    if (shared < fRamBase || shared >= end) {
        IOLog("PDBroadcomFullMAC: the firmware reports a bad shared area at 0x%08x\n", shared);
        return false;
    }
    fShared = shared;
    return true;
}

void PDBroadcomFullMAC::dumpConsole(void)
{
    char line[128];
    size_t used = 0;

    if (fConsole == 0)
        return;
    UInt32 buffer = tcmRead32(fConsole + kBcmConsoleBuffer);
    UInt32 size = tcmRead32(fConsole + kBcmConsoleSize);
    UInt32 write = tcmRead32(fConsole + kBcmConsoleWrite);
    if (size == 0 || size > 0x10000 || write >= size || (size_t)buffer + size > fTCMSize)
        return;
    for (int count = 0; fConsoleRead != write && count < 4096; count++) {
        char c = (char)*(volatile UInt8 *)(fTCM + buffer + fConsoleRead);

        fConsoleRead = (fConsoleRead + 1) % size;
        if (c == '\r')
            continue;
        if (c == '\n' || used == sizeof(line) - 1) {
            line[used] = '\0';
            if (used != 0)
                IOLog("PDBroadcomFullMAC: firmware: %s\n", line);
            used = 0;
            if (c == '\n')
                continue;
        }
        line[used++] = c;
    }
    if (used != 0) {
        line[used] = '\0';
        IOLog("PDBroadcomFullMAC: firmware: %s\n", line);
    }
}
