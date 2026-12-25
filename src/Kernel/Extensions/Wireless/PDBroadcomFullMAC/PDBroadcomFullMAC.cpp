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
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/vnode.h>

#include "BroadcomProtocol.h"

extern "C" {
void pd80211_lock(void);
void pd80211_unlock(void);
vnode_t vfs_rootvnode(void);
}

#define super IO80211Controller
OSDefineMetaClassAndStructors(PDBroadcomFullMAC, IO80211Controller);

static const char *const kFirmwarePath = "/Library/Firmware/brcm/brcmfmac43602-pcie.bin";
static const char *const kNvramPath = "/Library/Firmware/brcm/brcmfmac43602-pcie.txt";
static const int kRootWaitSeconds = 90;
static const size_t kMaxFileSize = 4 * 1024 * 1024;

bool PDBroadcomFullMAC::start(IOService *provider)
{
    int enabled = 1;

    if (!PE_parse_boot_argn("pdbcmdebug", &fDebug, sizeof(fDebug)))
        fDebug = 0;
    if (PE_parse_boot_argn("pdbcm", &enabled, sizeof(enabled)) && enabled == 0) {
        IOLog("PDBroadcomFullMAC: off by boot-arg\n");
        return false;
    }
    fPCI = OSDynamicCast(IOPCIDevice, provider);
    if (fPCI == NULL || !super::start(provider))
        return false;
    if (!bringUp()) {
        stop(provider);
        return false;
    }
    registerService();
    return true;
}

void PDBroadcomFullMAC::stop(IOService *provider)
{
    detach80211();
    detachWifi();
    tearDown();
    super::stop(provider);
}

void PDBroadcomFullMAC::detachWifi(void)
{
    struct bcm_wifi *wifi = fWifi;

    if (wifi == NULL)
        return;
    bcm_wifi_stop(wifi);
    pd80211_lock();
    fWifi = NULL;
    pd80211_unlock();
    bcm_wifi_detach(wifi);
}

void PDBroadcomFullMAC::free()
{
    OSSafeReleaseNULL(fControlLoop);
    super::free();
}

bool PDBroadcomFullMAC::createWorkLoop()
{
    if (fControlLoop == NULL)
        fControlLoop = IOWorkLoop::workLoop();
    return fControlLoop != NULL;
}

IOWorkLoop *PDBroadcomFullMAC::getWorkLoop() const
{
    return fControlLoop != NULL ? fControlLoop : super::getWorkLoop();
}

const OSString *PDBroadcomFullMAC::newVendorString() const
{
    return OSString::withCString("Broadcom");
}

const OSString *PDBroadcomFullMAC::newModelString() const
{
    return OSString::withCString("BCM43602 802.11ac");
}

static bool rootMounted(void)
{
    vnode_t root = vfs_rootvnode();

    if (root == NULLVP)
        return false;
    vnode_put(root);
    return true;
}

bool PDBroadcomFullMAC::waitForRoot(void)
{
    for (int i = 0; i < kRootWaitSeconds * 10 && !rootMounted(); i++)
        IOSleep(100);
    return rootMounted();
}

bool PDBroadcomFullMAC::loadFile(const char *path, UInt8 **bytes, size_t *size)
{
    vfs_context_t context = vfs_context_create(NULL);
    vnode_t vnode = NULLVP;
    struct vnode_attr attributes;
    UInt8 *buffer = NULL;
    size_t length = 0;
    int residual = 0;
    int error = vnode_open(path, FREAD, 0, 0, &vnode, context);

    if (error == 0) {
        VATTR_INIT(&attributes);
        VATTR_WANTED(&attributes, va_data_size);
        error = vnode_getattr(vnode, &attributes, context);
        if (error == 0 && (attributes.va_data_size == 0 || attributes.va_data_size > kMaxFileSize))
            error = EFBIG;
        if (error == 0) {
            length = (size_t)attributes.va_data_size;
            buffer = (UInt8 *)IOMalloc(length);
            if (buffer == NULL)
                error = ENOMEM;
        }
        if (error == 0) {
            error = vn_rdwr(UIO_READ, vnode, (caddr_t)buffer, (int)length, 0, UIO_SYSSPACE, 0,
                vfs_context_ucred(context), &residual, vfs_context_proc(context));
            if (error == 0 && residual != 0)
                error = EIO;
        }
        vnode_close(vnode, FREAD, context);
    }
    vfs_context_rele(context);
    if (error != 0) {
        if (buffer != NULL)
            IOFree(buffer, length);
        IOLog("PDBroadcomFullMAC: cannot read %s: %d\n", path, error);
        return false;
    }
    *bytes = buffer;
    *size = length;
    return true;
}

UInt8 *PDBroadcomFullMAC::convertNvram(const UInt8 *text, size_t size, size_t *length, size_t *capacity)
{
    UInt8 *out;

    *capacity = size + 16;
    out = (UInt8 *)IOMallocZero(*capacity);
    size_t used = 0;

    if (out == NULL)
        return NULL;
    for (size_t start = 0; start < size;) {
        size_t end = start;
        while (end < size && text[end] != '\n')
            end++;
        size_t first = start, last = end;
        while (first < last && (text[first] == ' ' || text[first] == '\t'))
            first++;
        while (last > first && (text[last - 1] == '\r' || text[last - 1] == ' ' || text[last - 1] == '\t'))
            last--;
        if (last > first && text[first] != '#') {
            memcpy(out + used, text + first, last - first);
            used += last - first;
            out[used++] = '\0';
        }
        start = end + 1;
    }
    used = (used + 1 + 3) & ~(size_t)3;
    UInt32 words = (UInt32)(used / 4) & 0xffff;
    UInt32 token = OSSwapHostToLittleInt32(words | (~words << 16));
    memcpy(out + used, &token, sizeof(token));
    used += sizeof(token);
    *length = used;
    return out;
}

bool PDBroadcomFullMAC::bringUp(void)
{
    if (!fPCI->open(this)) {
        IOLog("PDBroadcomFullMAC: cannot open the PCI device\n");
        return false;
    }
    fPCI->setMemoryEnable(true);
    fPCI->setBusMasterEnable(true);

    fRegisterMap = fPCI->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0, kIOMapInhibitCache);
    fTCMMap = fPCI->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress2, kIOMapInhibitCache);
    if (fRegisterMap == NULL || fTCMMap == NULL || fRegisterMap->getLength() < 0x3000) {
        IOLog("PDBroadcomFullMAC: cannot map the BARs\n");
        return false;
    }
    fRegisters = (volatile UInt8 *)fRegisterMap->getVirtualAddress();
    fTCM = (volatile UInt8 *)fTCMMap->getVirtualAddress();
    fTCMSize = (size_t)fTCMMap->getLength();
    IOLog("PDBroadcomFullMAC: pci %04x:%04x, registers %llu bytes, TCM %llu bytes\n",
        fPCI->configRead16(kIOPCIConfigVendorID), fPCI->configRead16(kIOPCIConfigDeviceID),
        (unsigned long long)fRegisterMap->getLength(), (unsigned long long)fTCMSize);

    if (!waitForRoot()) {
        IOLog("PDBroadcomFullMAC: no root file system for the firmware\n");
        return false;
    }
    if (!startFirmware())
        return false;

    fWifi = bcm_wifi_attach(this, fDebug);
    if (fWifi == NULL) {
        IOLog("PDBroadcomFullMAC: the 802.11 side did not attach\n");
        return false;
    }
    if (!attach80211(bcm_wifi_ic(fWifi))) {
        IOLog("PDBroadcomFullMAC: no network interface\n");
        return false;
    }
    return true;
}

bool PDBroadcomFullMAC::startFirmware(void)
{
    UInt8 *firmware = NULL, *nvramText = NULL, *nvram = NULL;
    size_t firmwareSize = 0, nvramTextSize = 0, nvramLength = 0, nvramCapacity = 0;
    bool ok = false;

    if (!attachChip())
        return false;
    if (!loadFile(kFirmwarePath, &firmware, &firmwareSize))
        return false;
    if (loadFile(kNvramPath, &nvramText, &nvramTextSize)) {
        nvram = convertNvram(nvramText, nvramTextSize, &nvramLength, &nvramCapacity);
        IOFree(nvramText, nvramTextSize);
    } else {
        IOLog("PDBroadcomFullMAC: no NVRAM file, the firmware runs on its defaults\n");
    }

    if (firmwareSize >= kBcmFirmwareRamSizeOffset + 8) {
        UInt32 magic, size;
        memcpy(&magic, firmware + kBcmFirmwareRamSizeOffset, 4);
        memcpy(&size, firmware + kBcmFirmwareRamSizeOffset + 4, 4);
        if (OSSwapLittleToHostInt32(magic) == kBcmFirmwareRamSizeMagic) {
            fRamSize = OSSwapLittleToHostInt32(size);
            IOLog("PDBroadcomFullMAC: firmware sets the RAM size to %u\n", fRamSize);
        }
    }

    ok = downloadFirmware(firmware, firmwareSize, nvram, nvramLength);
    IOFree(firmware, firmwareSize);
    if (nvram != NULL)
        IOFree(nvram, nvramCapacity);
    if (!ok)
        return false;

    if (!setUpRings() || !setUpInterrupt())
        return false;

    pd80211_lock();
    fRingsUp = true;
    enableInterrupts(true);
    for (UInt32 slot = 0; slot < kControlSlots; slot++)
        postControlBuffer(slot);
    for (UInt32 slot = 0; slot < fMaxRxPost; slot++)
        postRxBuffer(slot);
    commit(&fRxPostSubmit);
    pd80211_unlock();
    IOLog("PDBroadcomFullMAC: firmware up\n");
    if (fDebug != 0)
        dumpConsole();
    return true;
}

void PDBroadcomFullMAC::tearDown(void)
{
    if (fRingsUp) {
        pd80211_lock();
        enableInterrupts(false);
        fRingsUp = false;
        pd80211_unlock();
    }
    if (fInterruptSource != NULL) {
        fInterruptSource->disable();
        fInterruptLoop->removeEventSource(fInterruptSource);
        OSSafeReleaseNULL(fInterruptSource);
    }
    OSSafeReleaseNULL(fInterruptLoop);
    if (fRegisters != NULL && fCoreCount != 0)
        haltProcessor();
    if (fPCI->isOpen(this))
        fPCI->setBusMasterEnable(false);

    if (fFlow.pending != NULL)
        mbuf_freem(fFlow.pending);
    fFlow.pending = NULL;
    release(&fFlow.ring.area);
    release(&fControlSubmit.area);
    release(&fRxPostSubmit.area);
    release(&fControlComplete.area);
    release(&fTxComplete.area);
    release(&fRxComplete.area);
    release(&fScratch);
    release(&fRingUpdate);
    release(&fIoctlRequest);
    release(&fControlBuffers);
    release(&fRxBuffers);
    release(&fTxBuffers);
    if (fIoctlStage != NULL)
        IOFree(fIoctlStage, kControlSlotSize);
    fIoctlStage = NULL;

    fRegisters = NULL;
    fTCM = NULL;
    OSSafeReleaseNULL(fRegisterMap);
    OSSafeReleaseNULL(fTCMMap);
    if (fPCI->isOpen(this))
        fPCI->close(this);
}

bool PDBroadcomFullMAC::setUpInterrupt(void)
{
    int index = -1;

    fInterruptLoop = IOWorkLoop::workLoop();
    if (fInterruptLoop == NULL)
        return false;
    for (int i = 0; index < 0; i++) {
        int type = 0;

        if (fPCI->getInterruptType(i, &type) != kIOReturnSuccess)
            break;
        if (type & kIOInterruptTypePCIMessaged)
            index = i;
    }
    IOLog("PDBroadcomFullMAC: %s interrupt\n", index >= 0 ? "MSI" : "legacy");
    if (index < 0)
        index = 0;
    fInterruptSource = IOInterruptEventSource::interruptEventSource(this, interruptOccurred, fPCI, index);
    if (fInterruptSource == NULL || fInterruptLoop->addEventSource(fInterruptSource) != kIOReturnSuccess) {
        OSSafeReleaseNULL(fInterruptSource);
        return false;
    }
    fInterruptSource->enable();
    return true;
}

void PDBroadcomFullMAC::interruptOccurred(OSObject *owner, IOInterruptEventSource *source, int count)
{
    ((PDBroadcomFullMAC *)owner)->handleInterrupt();
}

extern "C" {

int bcm_bus_command(void *bus, uint32_t command, void *buffer, size_t length, int set)
{
    return ((PDBroadcomFullMAC *)bus)->command(command, buffer, length, set != 0);
}

int bcm_bus_tx_ready(void *bus)
{
    return ((PDBroadcomFullMAC *)bus)->transmitReady();
}

int bcm_bus_transmit(void *bus, mbuf_t m)
{
    return ((PDBroadcomFullMAC *)bus)->transmit(m);
}

void bcm_bus_close_flow(void *bus)
{
    ((PDBroadcomFullMAC *)bus)->closeFlowRing();
}

void bcm_bus_wait_eapol(void *bus)
{
    ((PDBroadcomFullMAC *)bus)->waitForEapol();
}

}
