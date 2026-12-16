// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef _PD_IONVME_CONTROLLER_H
#define _PD_IONVME_CONTROLLER_H

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/storage/IOStorage.h>
#include <IOKit/pci/IOPCIDevice.h>

#define kNVMEAssignedAddrKey "assigned-addresses"

class IONVMEDisk;

class IONVMEController : public IOService
{
    OSDeclareDefaultStructors(IONVMEController);
    friend class IONVMEDisk;

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;

    IOReturn readWrite(bool write, UInt64 block, UInt64 nblks,
                       IOMemoryDescriptor *buffer, UInt64 bufferOffset);
    IOReturn flush(void);
    // queues the request and returns, the completion runs once when all of it is done. An error
    // return means nothing was queued and the caller completes the request
    IOReturn submitAsync(bool write, UInt64 block, UInt64 nblks,
                         IOMemoryDescriptor *buffer, IOStorageCompletion *completion);

    UInt64 blockCount(void) const { return fBlockCount; }
    UInt32 blockSize(void) const { return fBlockSize; }
    const char *modelString(void) const { return fModel; }
    const char *serialString(void) const { return fSerial; }
    const char *firmwareString(void) const { return fFirmware; }

private:
    struct NVMeCommand {
        UInt8  opc;
        UInt8  fuse;
        UInt16 cid;
        UInt32 nsid;
        UInt64 rsvd2;
        UInt64 mptr;
        UInt64 prp1;
        UInt64 prp2;
        UInt32 cdw10;
        UInt32 cdw11;
        UInt32 cdw12;
        UInt32 cdw13;
        UInt32 cdw14;
        UInt32 cdw15;
    } __attribute__((packed));

    struct NVMeCompletion {
        UInt32 result;
        UInt32 rsvd;
        UInt16 sqHead;
        UInt16 sqId;
        UInt16 cid;
        UInt16 status;
    } __attribute__((packed));

    enum { kMaxSlots = 32 };

    // one IONVMEDisk request, split into commands of at most fMaxTransfer bytes
    struct NVMeRequest {
        NVMeRequest *next;
        IOMemoryDescriptor *buffer;
        IOStorageCompletion completion;
        UInt64 block;
        UInt64 nblks;
        UInt64 issued;
        UInt32 outstanding;
        IOReturn status;
        bool write;
    };

    // an I/O command in flight, its CID is the slot index. req NULL is a command a thread waits on
    // what a thread waiting on one command reads, kept on its stack: once the command completes its
    // slot can go to another command before the thread runs again
    struct NVMeWaiter {
        IOReturn status;
        bool done;
    };

    struct NVMeSlot {
        NVMeRequest *req;
        UInt64 offset;
        UInt32 bytes;
        struct NVMeWaiter *waiter;
        bool busy;
        bool bounce;
    };

    IOPCIDevice *fProvider;
    IOMemoryMap *fRegMap;
    IOMemoryDescriptor *fRegDesc;
    volatile UInt8 *fRegs;
    UInt32 fDoorbellStride;
    IOLock *fCommandLock;
    IONVMEDisk *fDisk;

    IOBufferMemoryDescriptor *fAdminSQMem;
    IOBufferMemoryDescriptor *fAdminCQMem;
    IOBufferMemoryDescriptor *fIOSQMem;
    IOBufferMemoryDescriptor *fIOCQMem;
    IOBufferMemoryDescriptor *fDMAMem;
    volatile NVMeCommand *fAdminSQ;
    volatile NVMeCompletion *fAdminCQ;
    volatile NVMeCommand *fIOSQ;
    volatile NVMeCompletion *fIOCQ;
    void *fDMABuffer;
    IOPhysicalAddress fDMAPhys;
    // one PRP list page per command slot, and a bounce buffer for data the PRP rules can't describe
    IOBufferMemoryDescriptor *fPRPListMem;
    IOBufferMemoryDescriptor *fBounceMem;
    UInt32 fPageSize;
    UInt32 fMaxTransfer;

    IOWorkLoop *fWorkLoop;
    IOInterruptEventSource *fInterruptSource;
    IOTimerEventSource *fTimer;
    IOLock *fQueueLock;
    int fIrqSource;
    volatile UInt32 fIntrCount;
    bool fUseInterrupts;
    bool fIOReady;
    bool fBounceBusy;
    bool fTimerArmed;
    UInt32 fInFlight;
    NVMeSlot fSlots[kMaxSlots];
    NVMeRequest *fPendingHead;
    NVMeRequest *fPendingTail;
    UInt16 fNextCID;
    UInt16 fAdminSQTail;
    UInt16 fAdminCQHead;
    UInt16 fIOSQTail;
    UInt16 fIOCQHead;
    bool fAdminCQPhase;
    bool fIOCQPhase;
    UInt32 fQueueDepth;
    UInt32 fNamespaceID;
    UInt64 fBlockCount;
    UInt32 fBlockSize;
    char fModel[41];
    char fSerial[21];
    char fFirmware[9];

    bool mapRegisters(void);
    bool allocQueues(void);
    bool allocTransferBuffers(void);
    void freeQueues(void);
    bool resetController(void);
    bool enableController(void);
    bool identifyController(void);
    bool identifyNamespace(UInt32 nsid);
    bool createIOQueues(void);

    IOReturn submitAdmin(NVMeCommand *cmd, UInt32 timeoutMs, UInt32 *resultOut = NULL);
    UInt16 postAdmin(NVMeCommand *cmd);
    IOReturn waitAdmin(UInt8 opc, UInt16 cid, UInt32 timeoutMs, UInt32 *resultOut);

    bool setupInterrupts(void);
    bool msixEnabled(void);
    void unmaskVector0(void);
    bool interruptFires(void);
    void checkInterruptDelivery(void);
    void teardownInterrupts(void);
    static void interruptOccurredStatic(OSObject *owner, IOInterruptEventSource *sender, int count);
    static void timerFiredStatic(OSObject *owner, IOTimerEventSource *sender);
    void serviceCompletions(void);
    UInt32 usableSlots(void) const { return fQueueDepth - 1; }
    int findFreeSlotLocked(void);
    void postIOLocked(NVMeCommand *cmd);
    void issuePendingLocked(NVMeRequest **doneList);
    void reapCompletionsLocked(NVMeRequest **doneList);
    void removePendingLocked(NVMeRequest *req);
    void finishRequests(NVMeRequest *doneList);
    void armTimerLocked(void);
    IOReturn submitIOWait(NVMeCommand *cmd, UInt32 timeoutMs);
    IOReturn submitIO(NVMeCommand *cmd, UInt32 timeoutMs);
    bool buildPRPs(IOMemoryDescriptor *buffer, UInt64 offset, UInt32 bytes, UInt32 slot,
                   UInt64 *prp1, UInt64 *prp2);
    IOReturn transferChunk(bool write, UInt64 lba, UInt32 nblks,
                           IOMemoryDescriptor *buffer, UInt64 offset, UInt32 slot);

    UInt32 regRead32(UInt32 offset) const;
    UInt64 regRead64(UInt32 offset) const;
    void regWrite32(UInt32 offset, UInt32 value) const;
    void regWrite64(UInt32 offset, UInt64 value) const;
    void ringAdminDoorbell(void);
    void ringIODoorbell(void);

    static void trimCopy(char *dst, size_t dstLen, const UInt8 *src, size_t srcLen);
};

#endif
