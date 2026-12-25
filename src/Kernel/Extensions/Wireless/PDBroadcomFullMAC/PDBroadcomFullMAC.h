// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Copyright (c) 2026 nyg

#ifndef PD_BROADCOM_FULLMAC_H
#define PD_BROADCOM_FULLMAC_H

#include "IO80211Controller.h"

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <sys/kpi_mbuf.h>

#include "BroadcomWiFi.h"

class PDBroadcomFullMAC : public IO80211Controller {
    OSDeclareDefaultStructors(PDBroadcomFullMAC);

public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual const OSString *newVendorString() const APPLE_KEXT_OVERRIDE;
    virtual const OSString *newModelString() const APPLE_KEXT_OVERRIDE;
    virtual void free() APPLE_KEXT_OVERRIDE;
    virtual bool createWorkLoop() APPLE_KEXT_OVERRIDE;
    virtual IOWorkLoop *getWorkLoop() const APPLE_KEXT_OVERRIDE;

    int command(UInt32 command, void *buffer, size_t length, bool set);
    bool transmitReady(void);
    int transmit(mbuf_t m);
    void closeFlowRing(void);
    void waitForEapol(void);

private:
    enum {
        kMaxCores = 32,
        kFlowRingID = 2,
        kFlowRingItems = 512,
        kFlowRingItemSize = 48,
        kRxSlots = 256,
        kTxSlots = 256,
        kPacketSlotSize = 2048,
        kControlSlots = 16,
        kIoctlSlots = 8,
        kControlSlotSize = 8192,
        kIoctlRequestSize = 1518,
        kControlIDBase = 0x10000,
        kIoctlTimeoutSeconds = 5,
        kEapolWaitMilliseconds = 1000,
    };

    enum FlowState { kFlowClosed, kFlowOpening, kFlowOpen, kFlowClosing };

    struct Core {
        UInt16 id;
        UInt16 revision;
        UInt32 base;
        UInt32 wrapper;
    };

    struct DmaArea {
        IOBufferMemoryDescriptor *memory;
        UInt8 *bytes;
        UInt64 address;
        size_t size;
    };

    struct Ring {
        DmaArea area;
        UInt32 writeIndex;
        UInt32 readIndex;
        UInt16 writePointer;
        UInt16 readPointer;
        UInt16 items;
        UInt16 itemSize;
    };

    struct FlowRing {
        Ring ring;
        FlowState state;
        mbuf_t pending;
    };

    bool bringUp(void);
    bool startFirmware(void);
    void tearDown(void);
    void detachWifi(void);
    bool waitForRoot(void);
    bool loadFile(const char *path, UInt8 **bytes, size_t *size);
    static UInt8 *convertNvram(const UInt8 *text, size_t size, size_t *length, size_t *capacity);

    UInt32 config32(UInt32 offset);
    void setConfig32(UInt32 offset, UInt32 value);
    void setWindow(UInt32 base);
    UInt32 backplaneRead(UInt32 address);
    void backplaneWrite(UInt32 address, UInt32 value);
    UInt32 pcieRead(UInt32 offset);
    void pcieWrite(UInt32 offset, UInt32 value);
    UInt32 tcmRead32(UInt32 offset);
    UInt16 tcmRead16(UInt32 offset);
    void tcmWrite32(UInt32 offset, UInt32 value);
    void tcmWrite16(UInt32 offset, UInt16 value);
    void tcmWriteBytes(UInt32 offset, const UInt8 *bytes, size_t length);

    bool scanCores(void);
    bool coreAddresses(UInt32 *erom, UInt32 *base, UInt32 *wrapper);
    const Core *findCore(UInt16 id, int index = 0) const;
    void disableCore(const Core *core, UInt32 preReset, UInt32 reset);
    void resetCore(const Core *core, UInt32 preReset, UInt32 reset, UInt32 postReset);
    void haltProcessor(void);
    void resetBus(void);
    bool attachChip(void);
    bool downloadFirmware(const UInt8 *firmware, size_t firmwareSize, const UInt8 *nvram, size_t nvramLength);
    void dumpConsole(void);

    bool allocate(DmaArea *area, size_t size);
    void release(DmaArea *area);
    bool setUpRings(void);
    bool setUpRing(Ring *ring, UInt16 items, UInt16 itemSize, UInt32 writeIndex, UInt32 readIndex, UInt32 *ringMemory);
    void *reserve(Ring *ring);
    void commit(Ring *ring);
    void drain(Ring *ring);
    void enableInterrupts(bool enable);
    bool setUpInterrupt(void);
    static void interruptOccurred(OSObject *owner, IOInterruptEventSource *source, int count);
    void handleInterrupt(void);
    void handleDeviceMailbox(void);
    void handleMailboxData(UInt32 data);
    void handleMessage(const UInt8 *message);
    void postControlBuffer(UInt32 slot);
    void postRxBuffer(UInt32 slot);
    mbuf_t copyPacket(const UInt8 *bytes, size_t length);
    int postTransmit(mbuf_t m);
    void finishTransmit(UInt32 slot);
    int openFlowRing(mbuf_t m);
    void flowCreated(UInt16 status);
    void waitWhileFlow(FlowState state, UInt64 deadline);
    bool eapolUnsent(void) const;

    IOPCIDevice *fPCI;
    IOWorkLoop *fControlLoop;
    int fDebug;
    IOWorkLoop *fInterruptLoop;
    IOInterruptEventSource *fInterruptSource;
    IOMemoryMap *fRegisterMap;
    IOMemoryMap *fTCMMap;
    volatile UInt8 *fRegisters;
    volatile UInt8 *fTCM;
    size_t fTCMSize;
    UInt32 fWindow;
    UInt32 fPCIe2Base;

    Core fCores[kMaxCores];
    UInt32 fCoreCount;
    UInt32 fChip;
    UInt32 fChipRevision;
    UInt32 fRamBase;
    UInt32 fRamSize;

    UInt32 fShared;
    UInt32 fMaxRxPost;
    UInt32 fDeviceMailbox;
    UInt32 fConsole;
    UInt32 fConsoleRead;

    DmaArea fScratch;
    DmaArea fRingUpdate;
    DmaArea fIoctlRequest;
    DmaArea fControlBuffers;
    DmaArea fRxBuffers;
    DmaArea fTxBuffers;
    Ring fControlSubmit;
    Ring fRxPostSubmit;
    Ring fControlComplete;
    Ring fTxComplete;
    Ring fRxComplete;
    FlowRing fFlow;

    bool fTxBusy[kTxSlots];
    bool fTxEapol[kTxSlots];
    UInt32 fTxNext;
    UInt32 fTxInFlight;
    bool fTxBlocked;

    UInt8 *fIoctlStage;
    UInt16 fTransaction;
    bool fIoctlBusy;
    bool fIoctlDone;
    UInt16 fIoctlLength;
    SInt16 fIoctlStatus;

    bool fRingsUp;
    bool fFirmwareHalted;
    struct bcm_wifi *fWifi;
};

#endif
