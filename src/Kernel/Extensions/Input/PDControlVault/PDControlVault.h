// PDControlVault.h - the command interface of a ControlVault fingerprint device (0a5c:5801), handed to cvfpd
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_CONTROLVAULT_H
#define PD_CONTROLVAULT_H

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOSharedDataQueue.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/IOUSBInterface.h>
#include <IOKit/usb/IOUSBPipe.h>
#include <kern/thread_call.h>

#include "PDControlVaultShared.h"

class PDControlVaultQueue : public IOSharedDataQueue {
    OSDeclareDefaultStructors(PDControlVaultQueue);
public:
    static PDControlVaultQueue *withCapacity(UInt32 size);
    void wake(void) { sendDataAvailableNotification(); }
    bool enqueueKeeping(void *data, UInt32 size, UInt32 keep);
};

class PDControlVaultUserClient;

// Interface 0: frames go out on bulk 0x01, the device says on interrupt 0x85 that a reply of n
// bytes waits on bulk 0x81, or sends an event there. The interrupt read stays pending for as
// long as the device is here, and every announced reply is read at once, whether or not a
// client is open, so nothing is ever left waiting on the device.
class PDControlVault : public IOService {
    OSDeclareDefaultStructors(PDControlVault);
public:
    enum { kQueueSize = 65536, kPending = 16, kBulkInSize = 65536 };

    virtual IOService *probe(IOService *provider, SInt32 *score) APPLE_KEXT_OVERRIDE;
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;
    virtual bool willTerminate(IOService *provider, IOOptionBits options) APPLE_KEXT_OVERRIDE;
    virtual bool didTerminate(IOService *provider, IOOptionBits options, bool *defer) APPLE_KEXT_OVERRIDE;

    IOReturn openClient(PDControlVaultUserClient *client);
    void closeClient(PDControlVaultUserClient *client);
    bool enter(void);
    void leave(void);
    IOReturn send(const UInt8 *b, UInt32 n);
    IOMemoryDescriptor *queueMemory(void);
    void setQueuePort(mach_port_t port);

private:
    bool findPipes(void);
    void offline(void);
    void shutdown(void);
    void submit(void);
    void readEnded(void);
    void again(UInt32 ms);
    void put(UInt32 kind, const void *data, UInt32 len);
    static void readDone(void *target, void *param, IOReturn status, UInt32 remaining);
    static void resubmit(thread_call_param_t self, thread_call_param_t);
    static void bulkWork(thread_call_param_t self, thread_call_param_t);
    void readReplies(void);

    IOUSBInterface *fInterface;
    IOUSBDevice *fDevice;
    IOUSBPipe *fIntrIn;
    IOUSBPipe *fBulkIn;
    IOUSBPipe *fBulkOut;
    IOLock *fLock;          // the queue, the client, the pending lengths
    IOLock *fWriteLock;     // one frame on bulk out at a time
    IOBufferMemoryDescriptor *fIntrMem;
    IOBufferMemoryDescriptor *fBulkMem;     // a reply as read
    UInt8 *fEntry;                          // a frame queue entry, header and frame
    IOBufferMemoryDescriptor *fTxMem;
    IOUSBCompletion fCompletion;
    thread_call_t fAgain;
    thread_call_t fBulk;
    UInt32 fIntrSize;
    UInt32 fDelay;
    UInt32 fPendingLen[kPending];
    UInt32 fPendingHead, fPendingCount;
    PDControlVaultQueue *fQueue;
    PDControlVaultUserClient *fClient;
    bool fOverflowed;
    int fUsers;
    UInt32 fReadsOut;
    volatile bool fOnline;
    bool fDown;
};

// cvfpd only: root, with the entitlement, one at a time.
class PDControlVaultUserClient : public IOUserClient {
    OSDeclareDefaultStructors(PDControlVaultUserClient);
public:
    virtual bool initWithTask(task_t owningTask, void *securityID, UInt32 type) APPLE_KEXT_OVERRIDE;
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;
    virtual IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) APPLE_KEXT_OVERRIDE;
    virtual IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) APPLE_KEXT_OVERRIDE;
    virtual IOReturn registerNotificationPort(mach_port_t port, UInt32 type, io_user_reference_t refCon) APPLE_KEXT_OVERRIDE;

private:
    static IOReturn sSend(PDControlVaultUserClient *self, void *, IOExternalMethodArguments *a);
    static const IOExternalMethodDispatch sMethods[kPDCVMethodCount];
    void close(void);

    PDControlVault *fOwner;
    mach_port_t fPort;
    UInt8 *fBuf;
    IOLock *fBufLock;
    bool fOpen;
};

#endif
