// PDUSBBluetooth.h - a Bluetooth controller on USB (class e0/01/01), its HCI handed to userland through a user client
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_USB_BLUETOOTH_H
#define PD_USB_BLUETOOTH_H

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOSharedDataQueue.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/IOUSBInterface.h>
#include <IOKit/usb/IOUSBPipe.h>
#include <kern/thread_call.h>

#include "PDBluetoothHCI.h"

// the input queue, with the wakeup the controller's removal needs
class PDBluetoothQueue : public IOSharedDataQueue {
    OSDeclareDefaultStructors(PDBluetoothQueue);
public:
    static PDBluetoothQueue *withCapacity(UInt32 size);
    void wake(void) { sendDataAvailableNotification(); }
    bool enqueueKeeping(void *data, UInt32 size, UInt32 keep);
};

class PDUSBBluetoothUserClient;

// The HCI interface (Bluetooth Core 5.4, Vol 4, Part B): commands go out as class requests
// on the default pipe, events come in on the interrupt endpoint, ACL data both ways on the
// bulk endpoints. Synchronous (SCO) data on the isochronous interface is not carried.
class PDUSBBluetooth : public IOService {
    OSDeclareDefaultStructors(PDUSBBluetooth);
public:
    enum { kQueueSize = 65536, kAclInBuffers = 2, kAclInSize = 1024, kEvtCap = 2 + 255 };

    virtual IOService *probe(IOService *provider, SInt32 *score) APPLE_KEXT_OVERRIDE;
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;
    virtual bool willTerminate(IOService *provider, IOOptionBits options) APPLE_KEXT_OVERRIDE;
    virtual bool didTerminate(IOService *provider, IOOptionBits options, bool *defer) APPLE_KEXT_OVERRIDE;

    // for the user client
    IOReturn openClient(PDUSBBluetoothUserClient *client);
    void closeClient(PDUSBBluetoothUserClient *client);
    bool enter(void);
    void leave(void);
    IOReturn send(UInt8 type, const UInt8 *b, UInt32 n);
    void info(struct pdbt_info *in);
    IOMemoryDescriptor *queueMemory(void);
    void setQueuePort(mach_port_t port);

private:
    struct Xfer {
        PDUSBBluetooth *owner;
        IOUSBPipe *pipe;
        IOBufferMemoryDescriptor *mem;
        UInt32 size;
        IOUSBCompletion completion;
        bool failing;       // the last read failed: say so once, not on every retry
        UInt32 delay;       // ms before the next read after an error, growing while they go on
        UInt32 gen;         // the read submitted last, and the last one whose completion ran; under fLock
        UInt32 doneGen;
        thread_call_t again;
    };
    struct Stream {
        UInt8 type;         // the H4 indicator of what it carries
        UInt8 header;       // header bytes before the length is known
        UInt32 cap;         // the largest packet kept
        UInt32 len;         // bytes gathered
        UInt32 skip;        // bytes still to drop of a packet too large
        UInt8 *mem;         // the indicator, then the packet
        UInt8 *buf;         // mem + 1
    };

    bool findPipes(void);
    void offline(void);
    void shutdown(void);
    void submit(Xfer *x);
    void readEnded(void);
    UInt32 backoff(Xfer *x, IOReturn r);
    static void readDone(void *target, void *param, IOReturn status, UInt32 remaining);
    static void resubmit(thread_call_param_t self, thread_call_param_t xfer);
    void again(Xfer *x, UInt32 ms);
    void feed(Stream *s, const UInt8 *p, UInt32 n, bool shortTransfer);
    UInt32 packetLength(const Stream *s) const;
    void queuePacket(Stream *s);
    IOReturn control(UInt8 type, UInt8 req, UInt16 value, UInt16 index, void *data, UInt16 len, UInt32 timeout, UInt32 *done);
    IOReturn bulkOut(const void *data, UInt32 len, UInt32 timeout);

    IOUSBInterface *fInterface;
    IOUSBDevice *fDevice;
    IOUSBPipe *fIntrIn;
    IOUSBPipe *fBulkIn;
    IOUSBPipe *fBulkOut;
    IOLock *fLock;          // the queue, the streams, the client
    IOLock *fWriteLock;     // one writer on the out pipes at a time
    IOBufferMemoryDescriptor *fTxMem;
    Xfer fEvt;
    Xfer fAcl[kAclInBuffers];
    Stream fEvtStream;
    Stream fAclStream;
    PDBluetoothQueue *fQueue;
    PDUSBBluetoothUserClient *fClient;
    UInt32 fDropped;
    bool fOverflowed;       // PDBT_H4_OVERFLOW is queued, nothing goes in until the client opens again
    int fUsers;             // method calls inside, stop() waits for them
    UInt32 fReadsOut;       // reads handed to a pipe and not completed yet; under fLock, shutdown() waits for 0
    volatile bool fOnline;
    bool fDown;             // shutdown() ran: the interface is closed, its pipes are not ours
};

// One host stack at a time: a root process that opens the controller gets its HCI.
class PDUSBBluetoothUserClient : public IOUserClient {
    OSDeclareDefaultStructors(PDUSBBluetoothUserClient);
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
    static IOReturn sSendCommand(PDUSBBluetoothUserClient *self, void *, IOExternalMethodArguments *a);
    static IOReturn sSendACL(PDUSBBluetoothUserClient *self, void *, IOExternalMethodArguments *a);
    IOReturn sendPacket(UInt8 type, IOExternalMethodArguments *a);
    static IOReturn sInfo(PDUSBBluetoothUserClient *self, void *, IOExternalMethodArguments *a);
    static const IOExternalMethodDispatch sMethods[kPDBTMethodCount];
    // the structure input, whichever way it came (inline, or a descriptor above 4 KB)
    IOReturn input(IOExternalMethodArguments *a, void *buf, UInt32 cap, UInt32 *len);
    void close(void);

    PDUSBBluetooth *fOwner;     // retained
    mach_port_t fPort;          // the queue's notification port, ours to release
    UInt8 *fBuf;            // a request's bytes, up to PDBT_MAX_PACKET
    IOLock *fBufLock;
    bool fOpen;
};

#endif
