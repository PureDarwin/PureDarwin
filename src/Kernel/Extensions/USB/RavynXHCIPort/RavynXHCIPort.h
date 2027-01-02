/*
 * RavynXHCIPort: minimal xHCI host controller driver + USB Mass Storage
 * (bulk-only transport) enumeration, for booting off a USB stick where no
 * AHCI/SATA disk is present. One host controller covers USB 1.1/2.0/3.x.
 *
 * Copyright (C) 2026 ravynOS Project. All rights reserved.
 * Copyright (c) 2026 The PureDarwin Project. Written for PureDarwin
 * from the structure of ravynOS's RavynAHCIPort, and contributed to ravynOS.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#ifndef _RAVYN_XHCI_PORT_H
#define _RAVYN_XHCI_PORT_H

#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/usb/USB.h>
#include "XHCI.h"

extern void XHCI_Log(const char *fmt, ...);

class RavynXHCIMassStorageDisk;
class RavynXHCIUSBBus;
class IOUSBDevice;

// a physically contiguous run of a transfer buffer
struct RavynXferSeg { UInt64 addr; UInt32 len; };
struct UASDevice;      // RavynXHCIUAS.inl
struct UASRing;
struct PDXferTRBSpan;

class RavynXHCIPort : public IOService
{
    OSDeclareDefaultStructors(RavynXHCIPort);
    friend class RavynXHCIMassStorageDisk;
    friend class RavynXHCIUSBBus;

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn message(UInt32 type, IOService *provider, void *argument = NULL) override;

    // called by RavynXHCIMassStorageDisk to move data via bulk-only transport
    IOReturn botTransfer(UInt32 slotId,
                         const void *cbwCB, UInt8 cbwLen,
                         UInt32 dataLen, bool dataIn,
                         IOMemoryDescriptor *buffer, UInt64 bufOff,
                         bool allowShort = false);

    // the largest data phase botTransfer moves through its reusable buffer
    static const UInt32 kBOTMaxTransferBytes = 1024 * 1024;
    // one dmesg line on how bot completions arrive, by interrupt or by the polling timers
    void logBOTState(const char *why);
    void logBOTProfile();
    // commands the drive of this slot takes at once
    UInt32 diskDepth(UInt32 slotId);
    bool interruptFires();
    void checkInterruptDelivery();
    int  fIrqSource;

private:
    // one tracked USB device slot that turned out to be mass storage
    struct MSCDevice {
        bool     valid;
        UInt32   slotId;
        UInt8    portNum;        // 0-based root hub port
        UInt8    bulkInEp;       // endpoint number, 1-15
        UInt8    bulkOutEp;
        UInt16   bulkMaxPacket;
        UInt64   capacityBlocks;
        UInt32   blockSize;
        char     vendor[9];
        char     product[17];
        UInt8    iface;          // bInterfaceNumber, for the bulk-only reset
        UInt8    cfgValue;       // bConfigurationValue, set again after a port reset
        UInt16   bulkOutMaxPacket;
        UInt8    bulkInBurst;    // SuperSpeed companion bMaxBurst, 0 below SuperSpeed
        UInt8    bulkOutBurst;
        UInt8    flushRefused;   // SYNCHRONIZE CACHE answered with a failure so many times, 3: not sent any more
    };

    // a bulk or interrupt endpoint with its own ring and queued async transfers
    enum { kBulkMaxTDs = 64 };
    struct BulkTD {
        IOUSBCompletion            completion;
        IOMemoryDescriptor       * client;
        IOBufferMemoryDescriptor * bounce;
        UInt32                     len;        // the transfer's, the bounce buffer's
        UInt32                     want;       // the caller's, at most len
        UInt64                     trbPhys;
        bool                       done;
        UInt8                      cc;
        UInt32                     residual;
    };
    // an isochronous transfer: one isoch TD per frame, IOC on the final frame
    enum { kIsocMaxTDs = 32, kIsocMaxFrames = 64 };
    struct IsocTD {
        IOUSBCompletion            completion;
        IOMemoryDescriptor       * client;
        IOBufferMemoryDescriptor * bounce;
        IOUSBIsocFrame           * frames;
        UInt32                     numFrames, len;
        UInt64                     trbPhys[kIsocMaxFrames];
        bool                       done, aborted;
    };
    struct BulkEndpoint {
        bool                       valid, in, isoch, interrupt;
        IsocTD                   * itd;
        UInt32                     slotId, dci;
        UInt16                     maxPkt;
        UInt8                      maxBurst;
        IOBufferMemoryDescriptor * ringMem;
        volatile XHCITRB          * ring;
        UInt32                     ringTRBs;
        UInt32                     enqueue;
        UInt8                      cycle;
        UInt32                     head, count;
        // aborts in progress or waiting: no doorbell until their Set TR Dequeue, and no release while any
        UInt32                     busy;
        // one abort at a time per endpoint; closing: being replaced, no new transfers; broken: an abort
        // could not move the ring past its tds, no transfers and no doorbell until one does
        bool                       aborting, closing, broken;
        UInt32                     errors;     // failed transfers in a row, for a log that thins out
        BulkTD                     td[kBulkMaxTDs];
    };

    IOService          * fProvider;
    IOPCIDevice        * fPCI;
    // dma below this mask, soc cores get 32-bit buffers
    UInt64                fDMAMask;
    // set when the controller is a non-coherent soc block (a dwc3 on a soc)
    bool                  fNonCoherent;
    IOMemoryDescriptor * fBARDesc;
    IOMemoryMap         * fBARMap;
    UInt64                fBARLength;
    volatile UInt8      * fCapRegs;
    volatile UInt8      * fOpRegs;
    volatile UInt8      * fRTRegs;
    volatile UInt8      * fDBRegs;
    UInt32                fMaxSlots;
    UInt32                fMaxPorts;
    UInt32                fContextSize; // 32 or 64 bytes/context
    IOLock              * fCmdLock;

    // interrupt-driven event ring (MSI or a device tree interrupt). waiters drain the ring, then sleep
    // until fEventGeneration moves, their deadline or a 2 ms backstop, without an interrupt 1 ms polling
    IOWorkLoop            * fWorkLoop;
    IOInterruptEventSource * fInterruptSource;
    bool                   fInterruptsEnabled;
    bool                   fPlatformInterrupt;
    IOLock               * fEventWaitLock;
    // one deliverer at a time, so an endpoint's completions keep their order; recursive for a
    // completion that waits on a transfer of its own from the bulk thread
    IORecursiveLock      * fDeliverLock;
    UInt32                 fEventWaitChannel;
    UInt32                 fEventGeneration;    // under fEventWaitLock, bumped when events are filed
    // under fEventLock: interrupts taken, events drained by them and by polling, and torn event reads
    UInt32                 fIntrCount;
    UInt32                 fIntrEvents;
    UInt32                 fPolledEvents;
    UInt32                 fTornEvents;
    uint64_t               fLastIntrTime;

    // IOUSBController-shaped view of this port, backing IOUSBDevice/IOUSBInterface for slots
    // enumerateSlotDevice() doesn't handle as hub or mass storage (see RavynXHCIUSBBus)
    RavynXHCIUSBBus      * fUSBBus;

    // USB2/USB3 root port pairing from the Supported Protocol caps, by 0-based port. a SuperSpeed
    // device must be enumerated through its USB3-view port or every transfer fails. 0xFF = no pairing
    UInt8                  fPortMajorRev[64];   // 2, 3, or 0 if unknown
    UInt8                  fPairedPort[64];     // 0xFF if none

    // hotplug: set once a root port has had enumeration attempted, so the poll thread doesn't repeat
    // Enable Slot/Address Device for one connect. cleared when CCS drops
    bool                   fPortOccupied[64];
    UInt8                  fResetTries[64];
    uint64_t               fVbusOnAt;
    volatile bool          fHotplugRunning;
    // a port status change event wakes the hotplug thread early, under fEventWaitLock
    bool                   fPortChangePending;
    UInt32                 fHotplugWaitChannel;
    // set once the controller is halted for a restart or the watchdog deadline
    volatile bool          fQuiesced;
    IONotifier           * fRestartNotifier;
    static void hotplugThread(void *arg, wait_result_t);
    void hotplugLoop();
    void pollHubPorts();
    void disconnectUSBDevices(UInt32 rootPort, UInt32 route, UInt32 mask);
    void handleRootPortDisconnect(UInt32 port0based, UInt32 portsc);

    // DCBAA: 64-bit device context pointers indexed by slot ID (0 unused)
    IOBufferMemoryDescriptor * fDCBAAMem;
    volatile UInt64           * fDCBAA;

    // scratchpad buffers (HCSPARAMS2), controller-owned memory referenced via DCBAA[0], all NULL if none needed
    IOBufferMemoryDescriptor * fScratchpadArrayMem;
    IOBufferMemoryDescriptor ** fScratchpadBufMem;
    UInt32                      fScratchpadCount;

    // command ring: single segment, linked to itself via a LINK TRB
    IOBufferMemoryDescriptor * fCmdRingMem;
    volatile XHCITRB          * fCmdRing;
    UInt32                      fCmdRingEnqueue;
    UInt8                       fCmdRingCycle;

    // primary event ring: single segment + one-entry segment table
    IOBufferMemoryDescriptor * fEventRingMem;
    volatile XHCITRB          * fEventRing;
    IOBufferMemoryDescriptor * fERSTMem;
    UInt32                      fEventRingDequeue;
    UInt8                       fEventRingCycle;

    // serviceEventRing() is the sole event ring consumer (under fEventLock) and files each completion
    // here for its waiter, so concurrent waiters never discard each other's events
    IOLock              * fEventLock;
    // one bulk-only command at a time, cbw, data and csw must not interleave
    IOLock              * fBOTLock;
    struct XferCompletion {
        volatile bool pending;
        UInt8         cc;
        UInt64        param;
        UInt32        status;
        UInt32        control;
        UInt32        shortResidual;
        UInt64        shortTRB;
        // when set, only events whose trb lies in the td being waited for are kept
        bool          matchActive;
        UInt64        matchRingBase;
        UInt32        matchStart;
        UInt32        matchCount;
    };
    XferCompletion fXferDone[64][32]; // [slotId][DCI]
    // last command completion (commands are serialized under fCmdLock)
    volatile UInt64 fCmdDoneParam;
    volatile bool   fCmdDonePending;
    UInt8           fCmdDoneCC;
    UInt32          fCmdDoneSlot;

    // per-slot device context, input context and transfer rings (EP0, bulk IN/OUT)
    struct SlotResources {
        IOBufferMemoryDescriptor * deviceCtxMem;
        IOBufferMemoryDescriptor * inputCtxMem;
        IOBufferMemoryDescriptor * ep0RingMem;
        IOBufferMemoryDescriptor * ep0PendingMem;
        bool                       ep0NeedsRecovery;
        volatile XHCITRB          * ep0Ring;
        UInt32                      ep0Enqueue;
        UInt8                       ep0Cycle;
        IOBufferMemoryDescriptor * bulkInRingMem;
        volatile XHCITRB          * bulkInRing;
        UInt32                      bulkInEnqueue;
        UInt8                       bulkInCycle;
        IOBufferMemoryDescriptor * bulkOutRingMem;
        volatile XHCITRB          * bulkOutRing;
        UInt32                      bulkOutEnqueue;
        UInt8                       bulkOutCycle;
    };
    SlotResources fSlots[64]; // index by slot ID, 0 unused
    UInt8 fSlotRootPort[64];  // 0-based root hub port for each slot
    IOUSBDevice *fUSBDeviceNubs[64];
    UInt32 fSlotRoute[64];
    struct HubDevice {
        bool valid, superSpeed;
        UInt8 rootPort, numPorts, depth;
        UInt32 route, connected, attempted;
        UInt8 retries[32];
    };
    HubDevice fHubs[64];

    MSCDevice fMSC[16];
    // drives switched to UAS, by slot. See RavynXHCIUAS.inl
    UASDevice * fUAS[64];
    IOLock    * fUASLock;
    bool uasStart(UInt32 slotId, UInt8 iface, const uint8_t *cfg, UInt32 total, UInt32 speed);
    bool uasTransfer(UInt32 slotId, const void *cdb, UInt8 cdbLen, UInt32 dataLen, bool dataIn,
                     IOMemoryDescriptor *buffer, UInt64 bufOff, bool allowShort, IOReturn *result);
    void uasEvent(UInt32 slot, UInt32 dci, UInt64 trb, UInt32 status);
    void uasTeardown(UInt32 slotId);
    void uasRecover(UASDevice *u);
    void uasFree(UASDevice *u);
    bool uasStopPipes(UASDevice *u);
    bool uasAllocRing(UASRing *r);
    UInt32 uasQueueTD(UASRing *r, UInt32 nseg, UInt32 len, UInt32 maxPkt, bool in,
                      const RavynXferSeg *segs, PDXferTRBSpan *span);
    RavynXHCIMassStorageDisk * fDiskNubs[16];
    // one bulk-only command at a time, and unplug takes it to retire an fMSC entry
    IOLock                   * fMSCLock;
    // dma buffers every bot command reuses under fMSCLock, three contiguous allocations per command
    // cost about a third of each 4 KiB read
    IOBufferMemoryDescriptor * fBOTCBWMem;
    IOBufferMemoryDescriptor * fBOTCSWMem;
    IOBufferMemoryDescriptor * fBOTDataMem;
    UInt64                     fBOTCommands;
    UInt64                     fBOTBytes;
    uint64_t                   fBOTTime;
    // maps a client's pages for reads and writes that skip the bounce buffer
    IODMACommand             * fMSCDMA;

    BulkEndpoint * fBulk[64][32]; // [slotId][dci], guarded by fEventLock
    volatile bool  fBulkThreadStarted;
    // isochronous rings open, the bulk thread polls fast while there are any
    volatile SInt32 fIsochOpen;
    volatile bool  fBulkStop;
    thread_t       fBulkThread;
    static void bulkThread(void *arg, wait_result_t);
    void deliverBulkCompletions();
    void waitEndpointIdle(BulkEndpoint *be);
    void wakeBulkThread();
    bool recordBulkEvent(UInt32 slot, UInt32 dci, UInt64 param, UInt32 status);
    void deliverIsochCompletions(UInt32 slot, UInt32 dci);
    void releaseEndpoint(BulkEndpoint *be);
    bool openTransferEndpoint(UInt32 slotId, UInt8 epNum, bool in, UInt16 maxPkt, bool interrupt, UInt8 bInterval);

    // context addressing is byte offsets scaled by fContextSize (HCCPARAMS1.CSZ, 32 or 64 bytes).
    // input context = control, slot, then endpoints by DCI 1..31, a device context lacks the control
    inline UInt32 inputCtxBytes(void) const  { return 33 * fContextSize; }
    inline UInt32 deviceCtxBytes(void) const { return 32 * fContextSize; }
    inline XHCIInputControlContext *inputCtl(void *ic) const
        { return (XHCIInputControlContext *)ic; }
    inline XHCISlotContext *inputSlot(void *ic) const
        { return (XHCISlotContext *)((UInt8 *)ic + fContextSize); }
    inline XHCIEndpointContext *inputEp(void *ic, UInt32 dci) const
        { return (XHCIEndpointContext *)((UInt8 *)ic + (1 + dci) * fContextSize); }
    inline XHCISlotContext *deviceSlot(void *dc) const
        { return (XHCISlotContext *)dc; }
    inline XHCIEndpointContext *deviceEp(void *dc, UInt32 dci) const
        { return (XHCIEndpointContext *)((UInt8 *)dc + dci * fContextSize); }

    inline UInt32 capRead32(UInt32 off) const
        { return *(volatile UInt32 *)(fCapRegs + off); }
    inline UInt32 opRead32(UInt32 off) const
        { return *(volatile UInt32 *)(fOpRegs + off); }
    inline void opWrite32(UInt32 off, UInt32 v) const
        { *(volatile UInt32 *)(fOpRegs + off) = v; }
    // 64-bit registers (DCBAAP, CRCR, ERSTBA, ERDP) go as two ordered 32-bit accesses, low first.
    // real hardware dropped single 64-bit writes (CRCR read back zero), as in linux lo_hi_writeq
    inline UInt64 opRead64(UInt32 off) const
        { UInt32 lo = opRead32(off); UInt32 hi = opRead32(off + 4); return ((UInt64)hi << 32) | lo; }
    inline void opWrite64(UInt32 off, UInt64 v) const
        { opWrite32(off, (UInt32)v); opWrite32(off + 4, (UInt32)(v >> 32)); }
    inline UInt32 rtRead32(UInt32 off) const
        { return *(volatile UInt32 *)(fRTRegs + off); }
    inline void rtWrite32(UInt32 off, UInt32 v) const
        { *(volatile UInt32 *)(fRTRegs + off) = v; }
    inline UInt64 rtRead64(UInt32 off) const
        { UInt32 lo = rtRead32(off); UInt32 hi = rtRead32(off + 4); return ((UInt64)hi << 32) | lo; }
    inline void rtWrite64(UInt32 off, UInt64 v) const
        { rtWrite32(off, (UInt32)v); rtWrite32(off + 4, (UInt32)(v >> 32)); }
    inline UInt32 portRead32(UInt32 port0based, UInt32 reg) const
        { return opRead32(XHCI_PORTREGS_BASE + port0based * XHCI_PORTREGS_SIZE + reg); }
    inline void portWrite32(UInt32 port0based, UInt32 reg, UInt32 v) const
        { opWrite32(XHCI_PORTREGS_BASE + port0based * XHCI_PORTREGS_SIZE + reg, v); }
    inline void ringDoorbell(UInt32 slot, UInt32 target) const
        {
            // make the TRB stores visible before the doorbell write, or the controller can sample a stale
            // ring, go idle and strand the queued TD
            __sync_synchronize();
            *(volatile UInt32 *)(fDBRegs + slot * 4) = target;
        }

    bool startDWC3(IOService *provider);
    bool startTegra(IOService *provider);
    bool startA733(IOService *provider);
    void quiesce(const char *why);
    static IOReturn restartHandler(void *target, void *refCon, UInt32 messageType,
                                   IOService *provider, void *messageArgument, vm_size_t argSize);
    // clean and invalidate cpu lines for memory the controller reads or writes
    void dmaFlush(const volatile void *va, UInt64 len) const;
    void dmaFlushContexts();

    bool resetController();
    void claimBIOSOwnership();
    void parseExtendedCapabilities();
    bool setupDCBAA();
    bool setupCommandRing();
    bool setupEventRing();
    void scanPorts();
    bool resetAndEnumeratePort(UInt32 port0based);

    bool allocRing(IOBufferMemoryDescriptor **outMem, volatile XHCITRB **outVirt, UInt32 trbCount);
    void pushTRB(volatile XHCITRB *ring, UInt32 &enqueue, UInt8 &cycle, UInt32 ringSizeTRBs,
                UInt64 param, UInt32 status, UInt32 control);

    // ring a command TRB and poll for its completion, returns true and fills outCC/outSlotId on success
    bool doCommand(UInt64 param, UInt32 status, UInt32 controlNoCycle,
                   UInt8 *outCC, UInt32 *outSlotId, UInt64 timeoutMs = 500);

    // poll the event ring for a transfer event on the given slot/endpoint
    bool waitTransferEvent(UInt32 slotId, UInt32 epDCI, UInt8 *outCC, UInt32 timeoutMs = 1000,
                           UInt32 *outResidual = NULL, UInt64 *outTRB = NULL);

    // sole event ring consumer: drains available events under fEventLock into fXferDone[][]/fCmdDone*
    // for their waiters. safe from multiple threads
    void serviceEventRing(bool fromInterrupt = false);
    void logInterruptState(const char *why);
    bool eventInTD(UInt32 slot, UInt32 dci, UInt64 trb) const;
    UInt32 eventGeneration();
    void sleepForEvent(UInt32 generation, uint64_t until, uint64_t since);

    void interruptOccurred(IOInterruptEventSource *sender, int count);
    static void interruptOccurredStatic(OSObject *owner, IOInterruptEventSource *sender, int count);

    bool enableSlot(UInt32 *outSlotId);
    bool disableSlot(UInt32 slotId);
    void freeSlotResources(UInt32 slotId);
    bool addressDevice(UInt32 slotId, UInt32 port0based, UInt32 routeString,
                       UInt32 speed, UInt16 &maxPacket0,
                       UInt32 parentHubSlot = 0, UInt32 parentPortNum = 0);
    bool sendAddressDeviceCommand(UInt32 slotId, UInt32 port0based, UInt32 routeString,
                                  UInt32 speed, UInt16 maxPkt, bool bsr,
                                  UInt32 parentHubSlot, UInt32 parentPortNum);
    bool controlTransfer(UInt32 slotId, const USBSetupPacket &setup,
                         void *buf, UInt16 len, bool in, UInt32 *done = NULL);
    bool configureBulkEndpoints(UInt32 slotId, UInt8 inEp, UInt16 inMaxPkt,
                                UInt8 outEp, UInt16 outMaxPkt, UInt8 inBurst = 0, UInt8 outBurst = 0);
    // after a stall: reset the endpoint, move its dequeue past the halted td, clear the device halt
    void recoverHaltedEndpoint(UInt32 slotId, UInt8 epNum, bool in);
    bool recoverEP0(UInt32 slotId);
    bool stopRing(UInt32 slotId, UInt32 dci, UInt64 deq, UInt8 cycle);
    // on success *outActual is the byte count moved, on failure *outCC is the completion code (0 = timeout)
    bool bulkTransfer(UInt32 slotId, UInt8 epNum, bool in,
                      IOBufferMemoryDescriptor *xferMem, UInt32 len, UInt32 timeoutMs,
                      UInt32 *outActual = NULL, UInt8 *outCC = NULL);
    // the same over a list of physical runs. *outLeaked is set when the controller could not be stopped
    // and may still touch the memory
    typedef RavynXferSeg XferSeg;
    bool bulkTransferSegs(UInt32 slotId, UInt8 epNum, bool in, const XferSeg *segs, UInt32 nseg,
                          IOBufferMemoryDescriptor *flushMem, UInt32 len, UInt32 timeoutMs,
                          UInt32 *outActual, UInt8 *outCC, bool *outLeaked);
    // the client's pages as runs, mapped into fMSCDMA until it is cleared. false when they do not fit a TD
    bool mapClientSegs(IODMACommand *&dma, IOMemoryDescriptor *buffer, UInt64 off, UInt32 len, bool in,
                       XferSeg *segs, UInt32 *nseg);
    // stop or reset the endpoint, move its dequeue past the abandoned td, then clear the device halt
    bool abortFailedTD(UInt32 slotId, UInt8 epNum, bool in);
    // bulk-only mass storage reset recovery (bot 5.3.4)
    void botResetRecovery(UInt32 mscIndex);
    bool botPortReset(UInt32 mscIndex);
    void abortCommandRing(unsigned type);
    IOBufferMemoryDescriptor *botBuffer(IOBufferMemoryDescriptor **cache, UInt32 cacheLen, UInt32 len);
    void botBufferDone(IOBufferMemoryDescriptor **cache, IOBufferMemoryDescriptor *mem);
    IOReturn botTransferLocked(UInt32 slotId, const void *cbwCB, UInt8 cbwLen,
                               UInt32 dataLen, bool dataIn,
                               IOMemoryDescriptor *buffer, UInt64 bufOff, bool allowShort);

public:
    // generic bulk endpoints for the IOUSBController bus, one ring each
    bool openBulkEndpoint(UInt32 slotId, UInt8 epNum, bool in, UInt16 maxPkt);
    // an interrupt IN endpoint takes the same queued transfers as a bulk one, each completing on its event
    bool openInterruptEndpoint(UInt32 slotId, UInt8 epNum, UInt16 maxPkt, UInt8 bInterval);
    IOReturn submitBulk(UInt32 slotId, UInt8 epNum, bool in, IOMemoryDescriptor *buffer,
                        UInt32 len, IOUSBCompletion *completion);
    // a synchronous transfer, timeoutMs 0: no limit. Its completion is delivered by the bulk thread (or
    // by whoever holds fDeliverLock), so a caller must not hold a lock a completion takes: it would wait
    // for ever, also after its timeout. A timeout stops the endpoint, and xHCI stops an endpoint, not one
    // transfer: every transfer queued on it completes with kIOReturnAborted, and asynchronous clients
    // submit theirs again.
    IOReturn bulkSync(UInt32 slotId, UInt8 epNum, bool in, IOMemoryDescriptor *buffer,
                      UInt32 len, UInt32 timeoutMs, UInt32 *done);
    IOReturn abortBulk(UInt32 slotId, UInt8 epNum, bool in, bool reset);
    // a synchronous transfer's completion, it wakes the caller waiting in bulkSync
    void bulkSyncDone(volatile UInt32 *result, IOReturn status, UInt32 remaining);
    // isochronous endpoints share the bulk rings and thread, each frame of a transfer is its own TD
    bool openIsochEndpoint(UInt32 slotId, UInt8 epNum, bool in, UInt16 maxPkt, UInt8 bInterval, UInt8 usbSpeed,
                           UInt8 mult = 0, UInt8 maxBurst = 0, UInt16 bytesPerInterval = 0);
    IOReturn submitIsoch(UInt32 slotId, UInt8 epNum, bool in, IOMemoryDescriptor *buffer, UInt32 numFrames,
                         IOUSBIsocFrame *frames, IOUSBCompletion *completion);
    // the controller's microframe index, a 14-bit counter of 125 us steps
    UInt32 microframeIndex();
private:

    // set the slot context Hub/NumberOfPorts/TTT via Configure Endpoint (only the A0 flag) so the xHC
    // accepts route strings for downstream devices
    bool markSlotAsHub(UInt32 slotId, UInt8 numPorts, bool multiTT,
                       UInt8 intrEp, UInt16 intrMaxPkt, UInt8 intrInterval);

    // hub class control requests (recipient = other/port)
    bool hubGetDescriptor(UInt32 slotId, bool superSpeed, void *buf, UInt16 len);
    bool hubSetDepth(UInt32 slotId, UInt16 depth);
    bool hubSetPortFeature(UInt32 slotId, UInt8 port1based, UInt16 feature);
    bool hubClearPortFeature(UInt32 slotId, UInt8 port1based, UInt16 feature);
    bool hubGetPortStatus(UInt32 slotId, UInt8 port1based, UInt32 *outStatus);

    // reset and enable one hub downstream port and enumerate its device with a hub-relative route,
    // depth-limited against a mis-parsed hub descriptor
    bool enumerateHubPort(UInt32 hubSlotId, UInt32 rootPort0based, UInt32 hubRouteString,
                          UInt8 port1based, bool superSpeedHub, int depth);

    // for an addressed slot, fetch the device descriptor, then recurse into hub ports or look for a
    // bulk-only mass storage interface and publish a disk nub
    bool enumerateSlotDevice(UInt32 slotId, UInt32 rootPort0based, UInt32 routeString,
                             UInt32 speed, int depth, UInt16 maxPkt0);
    bool evaluateEP0MaxPacket(UInt32 slotId, UInt16 maxPkt);

    bool tryEnumerateMassStorage(UInt32 port0based, UInt32 speed);
};

#endif // _RAVYN_XHCI_PORT_H
