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
#include <sys/errno.h>

#include "BroadcomProtocol.h"

extern "C" {
void pd80211_lock(void);
void pd80211_unlock(void);
int tsleep_nsec(const volatile void *ident, int priority, const char *message, uint64_t nanoseconds);
void wakeup(void *channel);
}

static const UInt64 kSecond = 1000000000ULL;
static const UInt64 kMillisecond = 1000000ULL;
static const UInt32 kIoctlRequestID = 0xfffe;

static inline UInt32 low32(UInt64 address)
{
    return OSSwapHostToLittleInt32((UInt32)address);
}

static inline UInt32 high32(UInt64 address)
{
    return OSSwapHostToLittleInt32((UInt32)(address >> 32));
}

static UInt64 uptimeNanoseconds(void)
{
    UInt64 now;

    absolutetime_to_nanoseconds(mach_absolute_time(), &now);
    return now;
}

bool PDBroadcomFullMAC::allocate(DmaArea *area, size_t size)
{
    area->memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        kIODirectionInOut | kIOMemoryPhysicallyContiguous, size, 0x00000000fffff000ULL);
    if (area->memory == NULL)
        return false;
    if (area->memory->prepare() != kIOReturnSuccess) {
        OSSafeReleaseNULL(area->memory);
        return false;
    }
    area->bytes = (UInt8 *)area->memory->getBytesNoCopy();
    area->address = area->memory->getPhysicalAddress();
    area->size = size;
    bzero(area->bytes, size);
    return true;
}

void PDBroadcomFullMAC::release(DmaArea *area)
{
    if (area->memory != NULL) {
        area->memory->complete();
        OSSafeReleaseNULL(area->memory);
    }
    area->bytes = NULL;
    area->address = 0;
    area->size = 0;
}

bool PDBroadcomFullMAC::setUpRing(Ring *ring, UInt16 items, UInt16 itemSize, UInt32 write, UInt32 read,
    UInt32 *ringMemory)
{
    if (!allocate(&ring->area, (size_t)items * itemSize))
        return false;
    ring->items = items;
    ring->itemSize = itemSize;
    ring->writeIndex = write;
    ring->readIndex = read;
    ring->writePointer = 0;
    ring->readPointer = 0;
    if (ringMemory != NULL) {
        tcmWrite16(*ringMemory + kBcmRingMemoryMaxItems, items);
        tcmWrite16(*ringMemory + kBcmRingMemoryItemSize, itemSize);
        tcmWrite32(*ringMemory + kBcmRingMemoryBaseLow, (UInt32)ring->area.address);
        tcmWrite32(*ringMemory + kBcmRingMemoryBaseHigh, (UInt32)(ring->area.address >> 32));
        *ringMemory += kBcmRingMemoryEntry;
    }
    return true;
}

bool PDBroadcomFullMAC::setUpRings(void)
{
    static const UInt32 kIndexStride = 4;
    UInt32 flags = tcmRead32(fShared + kBcmSharedFlags);
    UInt32 dataOffset = tcmRead32(fShared + kBcmSharedRxDataOffset);
    UInt32 info, ringMemory, h2dWrite, h2dRead, d2hWrite, d2hRead;
    UInt16 rxPost;

    if ((flags & kBcmSharedVersionMask) != kBcmSharedVersion || (flags & kBcmSharedIndexInHost) || dataOffset != 0) {
        IOLog("PDBroadcomFullMAC: this firmware is not handled: flags 0x%08x, data offset %u\n", flags, dataOffset);
        return false;
    }

    rxPost = tcmRead16(fShared + kBcmSharedMaxRxPost);
    fMaxRxPost = rxPost == 0 ? 255 : rxPost;
    if (fMaxRxPost > kRxSlots)
        fMaxRxPost = kRxSlots;
    fDeviceMailbox = tcmRead32(fShared + kBcmSharedDeviceMailbox);
    fConsole = tcmRead32(fShared + kBcmSharedConsole);
    fConsoleRead = 0;

    info = tcmRead32(fShared + kBcmSharedRingInfo);
    ringMemory = tcmRead32(info + offsetof(BcmRingInfo, ringMemory));
    h2dWrite = tcmRead32(info + offsetof(BcmRingInfo, hostToDeviceWrite));
    h2dRead = tcmRead32(info + offsetof(BcmRingInfo, hostToDeviceRead));
    d2hWrite = tcmRead32(info + offsetof(BcmRingInfo, deviceToHostWrite));
    d2hRead = tcmRead32(info + offsetof(BcmRingInfo, deviceToHostRead));

    if (!setUpRing(&fControlSubmit, 64, 40, h2dWrite, h2dRead, &ringMemory) ||
        !setUpRing(&fRxPostSubmit, 1024, 32, h2dWrite + kIndexStride, h2dRead + kIndexStride, &ringMemory) ||
        !setUpRing(&fControlComplete, 64, 24, d2hWrite, d2hRead, &ringMemory) ||
        !setUpRing(&fTxComplete, 1024, 16, d2hWrite + kIndexStride, d2hRead + kIndexStride, &ringMemory) ||
        !setUpRing(&fRxComplete, 1024, 32, d2hWrite + 2 * kIndexStride, d2hRead + 2 * kIndexStride, &ringMemory) ||
        !setUpRing(&fFlow.ring, kFlowRingItems, kFlowRingItemSize, h2dWrite + kFlowRingID * kIndexStride,
            h2dRead + kFlowRingID * kIndexStride, NULL)) {
        IOLog("PDBroadcomFullMAC: no memory for the rings\n");
        return false;
    }
    if (!allocate(&fScratch, 8) || !allocate(&fRingUpdate, 1024) || !allocate(&fIoctlRequest, 2048) ||
        !allocate(&fControlBuffers, (size_t)kControlSlots * kControlSlotSize) ||
        !allocate(&fRxBuffers, (size_t)kRxSlots * kPacketSlotSize) ||
        !allocate(&fTxBuffers, (size_t)kTxSlots * kPacketSlotSize)) {
        IOLog("PDBroadcomFullMAC: no memory for the buffers\n");
        return false;
    }
    tcmWrite32(fShared + kBcmSharedScratchLength, (UInt32)fScratch.size);
    tcmWrite32(fShared + kBcmSharedScratchLow, (UInt32)fScratch.address);
    tcmWrite32(fShared + kBcmSharedScratchHigh, (UInt32)(fScratch.address >> 32));
    tcmWrite32(fShared + kBcmSharedRingUpdateLength, (UInt32)fRingUpdate.size);
    tcmWrite32(fShared + kBcmSharedRingUpdateLow, (UInt32)fRingUpdate.address);
    tcmWrite32(fShared + kBcmSharedRingUpdateHigh, (UInt32)(fRingUpdate.address >> 32));

    fIoctlStage = (UInt8 *)IOMallocZero(kControlSlotSize);
    return fIoctlStage != NULL;
}

void *PDBroadcomFullMAC::reserve(Ring *ring)
{
    UInt16 next = (UInt16)((ring->writePointer + 1) % ring->items);
    UInt8 *item = ring->area.bytes + (size_t)ring->writePointer * ring->itemSize;

    if (next == ring->readPointer)
        ring->readPointer = tcmRead16(ring->readIndex);
    if (next == ring->readPointer)
        return NULL;
    bzero(item, ring->itemSize);
    ring->writePointer = next;
    return item;
}

void PDBroadcomFullMAC::commit(Ring *ring)
{
    __sync_synchronize();
    tcmWrite16(ring->writeIndex, ring->writePointer);
    pcieWrite(kBcmPCIe2HostToDevice0, 1);
}

void PDBroadcomFullMAC::drain(Ring *ring)
{
    for (int pass = 0; pass < 4; pass++) {
        UInt16 write = tcmRead16(ring->writeIndex);

        if (write >= ring->items || write == ring->readPointer)
            return;
        UInt16 end = write > ring->readPointer ? write : ring->items;
        while (ring->readPointer < end) {
            handleMessage(ring->area.bytes + (size_t)ring->readPointer * ring->itemSize);
            ring->readPointer++;
        }
        if (ring->readPointer >= ring->items)
            ring->readPointer = 0;
        tcmWrite16(ring->readIndex, ring->readPointer);
    }
}

void PDBroadcomFullMAC::enableInterrupts(bool enable)
{
    pcieWrite(kBcmPCIe2MailboxMask, enable ? kBcmMailboxFunction0 | kBcmMailboxDoorbells : 0);
}

void PDBroadcomFullMAC::handleInterrupt(void)
{
    UInt32 status;
    UInt16 posted;

    pd80211_lock();
    status = fRingsUp ? pcieRead(kBcmPCIe2MailboxInt) : 0;
    if (status != 0 && status != 0xffffffff) {
        enableInterrupts(false);
        pcieWrite(kBcmPCIe2MailboxInt, status);
        if (status & kBcmMailboxFunction0)
            handleDeviceMailbox();
        drain(&fControlComplete);
        posted = fRxPostSubmit.writePointer;
        drain(&fRxComplete);
        if (fRxPostSubmit.writePointer != posted)
            commit(&fRxPostSubmit);
        drain(&fTxComplete);
        enableInterrupts(true);
    }
    pd80211_unlock();
}

void PDBroadcomFullMAC::handleMailboxData(UInt32 data)
{
    if (data & kBcmDeviceFirmwareHalted) {
        IOLog("PDBroadcomFullMAC: the firmware halted\n");
        fFirmwareHalted = true;
        dumpConsole();
        fIoctlDone = true;
        fIoctlStatus = -1;
        wakeup(&fIoctlDone);
    }
}

void PDBroadcomFullMAC::handleDeviceMailbox(void)
{
    if (fDeviceMailbox == 0)
        return;
    UInt32 data = tcmRead32(fDeviceMailbox);
    if (data == 0 || data == 0xffffffff)
        return;
    tcmWrite32(fDeviceMailbox, 0);
    handleMailboxData(data);
}

mbuf_t PDBroadcomFullMAC::copyPacket(const UInt8 *bytes, size_t length)
{
    mbuf_t m = NULL;
    unsigned int chunks = 1;

    if (length == 0 || mbuf_allocpacket(MBUF_DONTWAIT, length, &chunks, &m) != 0)
        return NULL;
    memcpy(mbuf_data(m), bytes, length);
    mbuf_setlen(m, length);
    mbuf_pkthdr_setlen(m, length);
    return m;
}

void PDBroadcomFullMAC::handleMessage(const UInt8 *message)
{
    const BcmMsgHeader *header = (const BcmMsgHeader *)message;
    UInt32 request = OSSwapLittleToHostInt32(header->requestID);

    switch (header->type) {
    case kBcmMsgIoctlDone: {
        const BcmIoctlDone *done = (const BcmIoctlDone *)message;
        UInt32 slot = request - kControlIDBase;
        bool valid = request >= kControlIDBase && slot < kControlSlots;
        size_t length = OSSwapLittleToHostInt16(done->responseLength);

        if (fIoctlBusy && !fIoctlDone && OSSwapLittleToHostInt16(done->transaction) == fTransaction) {
            if (length > kControlSlotSize || !valid)
                length = valid ? kControlSlotSize : 0;
            if (length != 0)
                memcpy(fIoctlStage, fControlBuffers.bytes + (size_t)slot * kControlSlotSize, length);
            fIoctlLength = (UInt16)length;
            fIoctlStatus = (SInt16)OSSwapLittleToHostInt16(done->completion.status);
            fIoctlDone = true;
            wakeup(&fIoctlDone);
        }
        if (valid)
            postControlBuffer(slot);
        break;
    }
    case kBcmMsgEvent: {
        const BcmEventDone *event = (const BcmEventDone *)message;
        UInt32 slot = request - kControlIDBase;
        size_t length = OSSwapLittleToHostInt16(event->length);

        if (request < kControlIDBase || slot >= kControlSlots)
            break;
        if (fWifi != NULL && length != 0 && length <= kControlSlotSize) {
            mbuf_t m = copyPacket(fControlBuffers.bytes + (size_t)slot * kControlSlotSize, length);
            if (m != NULL)
                bcm_wifi_event(fWifi, m);
        }
        postControlBuffer(slot);
        break;
    }
    case kBcmMsgRxDone: {
        const BcmRxDone *rx = (const BcmRxDone *)message;
        size_t offset = OSSwapLittleToHostInt16(rx->dataOffset);
        size_t length = OSSwapLittleToHostInt16(rx->dataLength);

        UInt32 slot = request - 1;

        if (request == 0 || slot >= kRxSlots)
            break;
        if (fWifi != NULL && length != 0 && offset + length <= kPacketSlotSize) {
            mbuf_t m = copyPacket(fRxBuffers.bytes + (size_t)slot * kPacketSlotSize + offset, length);
            if (m != NULL)
                bcm_wifi_frame(fWifi, m);
        }
        postRxBuffer(slot);
        break;
    }
    case kBcmMsgTxStatus:
        if (request >= 1 && request <= kTxSlots)
            finishTransmit(request - 1);
        break;
    case kBcmMsgFlowCreateDone: {
        const BcmCompletion *done = (const BcmCompletion *)message;
        flowCreated(OSSwapLittleToHostInt16(done->status));
        break;
    }
    case kBcmMsgFlowDeleteDone:
        if (fFlow.state == kFlowClosing) {
            fFlow.state = kFlowClosed;
            wakeup(&fFlow);
        }
        break;
    case kBcmMsgDeviceMailbox: {
        const BcmDeviceMailbox *mailbox = (const BcmDeviceMailbox *)message;
        handleMailboxData(OSSwapLittleToHostInt32(mailbox->data));
        break;
    }
    case kBcmMsgGeneralStatus:
    case kBcmMsgRingStatus: {
        const BcmCompletion *done = (const BcmCompletion *)message;
        IOLog("PDBroadcomFullMAC: status message %u, status %u, ring %u\n", header->type,
            OSSwapLittleToHostInt16(done->status), OSSwapLittleToHostInt16(done->flowRing));
        break;
    }
    case kBcmMsgIoctlAck:
        break;
    default:
        IOLog("PDBroadcomFullMAC: unexpected message %u\n", header->type);
        break;
    }
}

void PDBroadcomFullMAC::postControlBuffer(UInt32 slot)
{
    BcmControlBufferPost *post = (BcmControlBufferPost *)reserve(&fControlSubmit);
    UInt64 address = fControlBuffers.address + (UInt64)slot * kControlSlotSize;

    if (post == NULL)
        return;
    post->header.type = slot < kIoctlSlots ? kBcmMsgIoctlBufferPost : kBcmMsgEventBufferPost;
    post->header.requestID = OSSwapHostToLittleInt32(kControlIDBase + slot);
    post->length = OSSwapHostToLittleInt16(kControlSlotSize);
    post->buffer.low = low32(address);
    post->buffer.high = high32(address);
    commit(&fControlSubmit);
}

void PDBroadcomFullMAC::postRxBuffer(UInt32 slot)
{
    BcmRxBufferPost *post = (BcmRxBufferPost *)reserve(&fRxPostSubmit);
    UInt64 address = fRxBuffers.address + (UInt64)slot * kPacketSlotSize;

    if (post == NULL)
        return;
    post->header.type = kBcmMsgRxBufferPost;
    post->header.requestID = OSSwapHostToLittleInt32(slot + 1);
    post->dataLength = OSSwapHostToLittleInt16(kPacketSlotSize);
    post->data.low = low32(address);
    post->data.high = high32(address);
}

int PDBroadcomFullMAC::command(UInt32 command, void *buffer, size_t length, bool set)
{
    BcmIoctlRequest *request;
    size_t input = length < kIoctlRequestSize ? length : kIoctlRequestSize;
    size_t output = length < kControlSlotSize ? length : kControlSlotSize;
    UInt64 deadline;
    int error = 0;

    pd80211_lock();
    while (fIoctlBusy)
        tsleep_nsec(&fIoctlBusy, 0, "bcmioctl", 0xffffffffffffffffULL);
    if (!fRingsUp || fFirmwareHalted) {
        pd80211_unlock();
        return ENXIO;
    }
    request = (BcmIoctlRequest *)reserve(&fControlSubmit);
    if (request == NULL) {
        pd80211_unlock();
        return EBUSY;
    }
    fIoctlBusy = true;
    bzero(fIoctlRequest.bytes, fIoctlRequest.size);
    if (buffer != NULL && input != 0)
        memcpy(fIoctlRequest.bytes, buffer, input);
    fTransaction++;
    fIoctlDone = false;
    fIoctlLength = 0;
    fIoctlStatus = 0;
    request->header.type = kBcmMsgIoctl;
    request->header.requestID = OSSwapHostToLittleInt32(kIoctlRequestID);
    request->command = OSSwapHostToLittleInt32(command);
    request->transaction = OSSwapHostToLittleInt16(fTransaction);
    request->inputLength = OSSwapHostToLittleInt16((UInt16)input);
    request->outputLength = OSSwapHostToLittleInt16((UInt16)output);
    request->buffer.low = low32(fIoctlRequest.address);
    request->buffer.high = high32(fIoctlRequest.address);
    commit(&fControlSubmit);

    deadline = uptimeNanoseconds() + kIoctlTimeoutSeconds * kSecond;
    while (!fIoctlDone) {
        UInt64 now = uptimeNanoseconds();

        if (now >= deadline)
            break;
        tsleep_nsec(&fIoctlDone, 0, "bcmioctl", deadline - now);
    }
    if (!fIoctlDone) {
        IOLog("PDBroadcomFullMAC: command %u timed out\n", command);
        dumpConsole();
        fTransaction++;
        error = ETIMEDOUT;
    } else if (fFirmwareHalted) {
        error = ENXIO;
    } else if (fIoctlStatus < 0) {
        error = EIO;
    } else if (!set && buffer != NULL) {
        size_t copied = fIoctlLength < length ? fIoctlLength : length;
        memcpy(buffer, fIoctlStage, copied);
    }
    fIoctlBusy = false;
    wakeup(&fIoctlBusy);
    pd80211_unlock();
    return error;
}

bool PDBroadcomFullMAC::transmitReady(void)
{
    if (!fRingsUp || fFirmwareHalted)
        return false;
    if (fTxInFlight < kTxSlots - 1 && (fFlow.state == kFlowOpen || fFlow.state == kFlowClosed))
        return true;
    fTxBlocked = true;
    return false;
}

int PDBroadcomFullMAC::transmit(mbuf_t m)
{
    size_t length = mbuf_pkthdr_len(m);

    if (length >= 14 && length - 14 <= kPacketSlotSize && fRingsUp) {
        if (fFlow.state == kFlowOpen)
            return postTransmit(m);
        if (fFlow.state == kFlowClosed)
            return openFlowRing(m);
    }
    mbuf_freem(m);
    return EINVAL;
}

int PDBroadcomFullMAC::postTransmit(mbuf_t m)
{
    size_t length = mbuf_pkthdr_len(m);
    UInt32 slot = kTxSlots;
    BcmTxPost *post;

    for (UInt32 i = 0; i < kTxSlots; i++) {
        UInt32 candidate = (fTxNext + i) % kTxSlots;
        if (!fTxBusy[candidate]) {
            slot = candidate;
            break;
        }
    }
    post = slot < kTxSlots ? (BcmTxPost *)reserve(&fFlow.ring) : NULL;
    if (post == NULL) {
        fTxBlocked = true;
        mbuf_freem(m);
        return ENOBUFS;
    }
    UInt64 address = fTxBuffers.address + (UInt64)slot * kPacketSlotSize;
    mbuf_copydata(m, 0, sizeof(post->ethernetHeader), post->ethernetHeader);
    mbuf_copydata(m, sizeof(post->ethernetHeader), length - sizeof(post->ethernetHeader),
        fTxBuffers.bytes + (size_t)slot * kPacketSlotSize);
    mbuf_freem(m);
    post->header.type = kBcmMsgTxPost;
    post->header.requestID = OSSwapHostToLittleInt32(slot + 1);
    post->flags = kBcmTxFlag8023;
    post->segments = 1;
    post->data.low = low32(address);
    post->data.high = high32(address);
    post->dataLength = OSSwapHostToLittleInt16((UInt16)(length - sizeof(post->ethernetHeader)));
    fTxBusy[slot] = true;
    fTxEapol[slot] = post->ethernetHeader[12] == 0x88 && post->ethernetHeader[13] == 0x8e;
    fTxInFlight++;
    fTxNext = (slot + 1) % kTxSlots;
    commit(&fFlow.ring);
    return 0;
}

void PDBroadcomFullMAC::finishTransmit(UInt32 slot)
{
    if (!fTxBusy[slot])
        return;
    fTxBusy[slot] = false;
    fTxInFlight--;
    if (fTxEapol[slot]) {
        fTxEapol[slot] = false;
        wakeup(&fFlow);
    }
    if (fTxBlocked) {
        fTxBlocked = false;
        if (fWifi != NULL)
            bcm_wifi_tx_restart(fWifi);
    }
}

int PDBroadcomFullMAC::openFlowRing(mbuf_t m)
{
    BcmFlowCreate *create = (BcmFlowCreate *)reserve(&fControlSubmit);

    if (create == NULL) {
        mbuf_freem(m);
        return ENOBUFS;
    }
    bzero(fFlow.ring.area.bytes, fFlow.ring.area.size);
    fFlow.ring.writePointer = 0;
    fFlow.ring.readPointer = 0;
    tcmWrite16(fFlow.ring.readIndex, 0);
    tcmWrite16(fFlow.ring.writeIndex, 0);

    create->header.type = kBcmMsgFlowCreate;
    mbuf_copydata(m, 0, sizeof(create->destination), create->destination);
    mbuf_copydata(m, sizeof(create->destination), sizeof(create->source), create->source);
    create->flowRing = OSSwapHostToLittleInt16(kFlowRingID);
    create->maxItems = OSSwapHostToLittleInt16(kFlowRingItems);
    create->itemSize = OSSwapHostToLittleInt16(kFlowRingItemSize);
    create->ring.low = low32(fFlow.ring.area.address);
    create->ring.high = high32(fFlow.ring.area.address);
    fFlow.state = kFlowOpening;
    fFlow.pending = m;
    commit(&fControlSubmit);
    return 0;
}

void PDBroadcomFullMAC::flowCreated(UInt16 status)
{
    mbuf_t m = fFlow.pending;

    if (fFlow.state != kFlowOpening)
        return;
    fFlow.pending = NULL;
    fFlow.state = status == 0 ? kFlowOpen : kFlowClosed;
    if (status != 0)
        IOLog("PDBroadcomFullMAC: flow ring not created: %u\n", status);
    if (m != NULL && status == 0)
        postTransmit(m);
    else if (m != NULL)
        mbuf_freem(m);
    wakeup(&fFlow);
    if (fWifi != NULL)
        bcm_wifi_tx_restart(fWifi);
}

void PDBroadcomFullMAC::waitWhileFlow(FlowState state, UInt64 deadline)
{
    UInt64 now;

    while (fFlow.state == state && (now = uptimeNanoseconds()) < deadline)
        tsleep_nsec(&fFlow, 0, "bcmflow", deadline - now);
}

void PDBroadcomFullMAC::closeFlowRing(void)
{
    UInt64 deadline = uptimeNanoseconds() + kSecond;
    BcmFlowDelete *remove;

    pd80211_lock();
    if (fFlow.pending != NULL)
        mbuf_freem(fFlow.pending);
    fFlow.pending = NULL;
    waitWhileFlow(kFlowOpening, deadline);
    if (fFlow.state == kFlowOpen && (remove = (BcmFlowDelete *)reserve(&fControlSubmit)) != NULL) {
        remove->header.type = kBcmMsgFlowDelete;
        remove->flowRing = OSSwapHostToLittleInt16(kFlowRingID);
        fFlow.state = kFlowClosing;
        commit(&fControlSubmit);
        waitWhileFlow(kFlowClosing, deadline);
    }
    fFlow.state = kFlowClosed;
    bzero(fTxBusy, sizeof(fTxBusy));
    bzero(fTxEapol, sizeof(fTxEapol));
    fTxInFlight = 0;
    fTxBlocked = false;
    wakeup(&fFlow);
    pd80211_unlock();
}

bool PDBroadcomFullMAC::eapolUnsent(void) const
{
    for (UInt32 slot = 0; slot < kTxSlots; slot++) {
        if (fTxEapol[slot])
            return true;
    }
    return fFlow.pending != NULL;
}

void PDBroadcomFullMAC::waitForEapol(void)
{
    UInt64 deadline;

    pd80211_lock();
    deadline = uptimeNanoseconds() + kEapolWaitMilliseconds * kMillisecond;
    while (eapolUnsent()) {
        UInt64 now = uptimeNanoseconds();
        if (now >= deadline) {
            IOLog("PDBroadcomFullMAC: a handshake frame is still unsent\n");
            break;
        }
        tsleep_nsec(&fFlow, 0, "bcmeapol", deadline - now);
    }
    pd80211_unlock();
}
