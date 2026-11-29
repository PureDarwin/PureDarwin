// PDUSBBluetooth.h - a Bluetooth controller on USB (class e0/01/01), its HCI handed to userland as /dev/bthciN
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_USB_BLUETOOTH_H
#define PD_USB_BLUETOOTH_H

#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/IOUSBInterface.h>
#include <IOKit/usb/IOUSBPipe.h>
#include <kern/thread_call.h>
#include <sys/select.h>

#include "PDBluetoothHCI.h"

// Puts a device whose own class is Bluetooth (e0/01/01) into its first configuration,
// so PDUSBBluetooth can match the interface. Multi-function devices (ef/02/01) get there
// through IOUSBCompositeDriver.
class PDUSBBluetoothConfig : public IOService {
    OSDeclareDefaultStructors(PDUSBBluetoothConfig);
public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
};

// The HCI interface (Bluetooth Core 5.4, Vol 4, Part B): commands go out as class requests
// on the default pipe, events come in on the interrupt endpoint, ACL data both ways on the
// bulk endpoints. Synchronous (SCO) data on the isochronous interface is not carried.
class PDUSBBluetooth : public IOService {
    OSDeclareDefaultStructors(PDUSBBluetooth);
public:
    enum { kMaxUnits = 4, kQueueSize = 65536, kAclInBuffers = 2, kAclInSize = 1024, kEvtCap = 2 + 255 };

    virtual IOService *probe(IOService *provider, SInt32 *score) APPLE_KEXT_OVERRIDE;
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;

    // the character device, called by the cdevsw entries
    int devOpen(void);
    int devClose(void);
    int devRead(struct uio *uio, int flags);
    int devWrite(struct uio *uio, int flags);
    int devIoctl(u_long cmd, caddr_t data);
    int devSelect(int which, void *wql, struct proc *p);

private:
    struct Xfer {
        PDUSBBluetooth *owner;
        IOUSBPipe *pipe;
        IOBufferMemoryDescriptor *mem;
        UInt32 size;
        IOUSBCompletion completion;
        volatile bool busy;
        bool failing;       // the last submit failed: say so once, not on every retry
        thread_call_t again;
    };
    // a packet stream cut back into packets by the length in each header
    struct Stream {
        UInt8 type;         // the H4 indicator of what it carries
        UInt8 header;       // header bytes before the length is known
        UInt32 cap;         // the largest packet kept
        UInt32 len;         // bytes gathered
        UInt32 skip;        // bytes still to drop of a packet too large
        UInt8 *buf;
    };

    bool findPipes(void);
    void submit(Xfer *x);
    static void readDone(void *target, void *param, IOReturn status, UInt32 remaining);
    static void resubmit(thread_call_param_t self, thread_call_param_t xfer);
    void again(Xfer *x, UInt32 ms);
    void feed(Stream *s, const UInt8 *p, UInt32 n, bool shortTransfer);
    UInt32 packetLength(const Stream *s) const;
    void queuePacket(UInt8 type, const UInt8 *p, UInt32 n);
    void ringPut(const UInt8 *p, UInt32 n);
    void ringGet(UInt8 *p, UInt32 n);
    bool enter(void);
    void leave(void);
    IOReturn control(UInt8 type, UInt8 req, UInt16 value, UInt16 index, void *data, UInt16 len, UInt32 timeout, UInt32 *done);
    IOReturn bulkOut(const void *data, UInt32 len, UInt32 timeout);

    IOUSBInterface *fInterface;
    IOUSBDevice *fDevice;
    IOUSBPipe *fIntrIn;
    IOUSBPipe *fBulkIn;
    IOUSBPipe *fBulkOut;
    IOLock *fLock;          // the queue, the streams, the open state
    IOLock *fWriteLock;     // one writer on the out pipes at a time
    IOLock *fReadLock;      // one reader of fRxBuf at a time
    UInt8 *fRxBuf;          // a packet on its way out of the ring, copied to the reader without fLock
    IOBufferMemoryDescriptor *fTxMem;
    Xfer fEvt;
    Xfer fAcl[kAclInBuffers];
    Stream fEvtStream;
    Stream fAclStream;
    UInt8 *fRing;
    UInt32 fHead, fTail, fUsed, fPackets;
    UInt32 fDropped;
    struct selinfo fReadSel;
    void *fNode;
    int fMinor;
    int fUsers;             // syscalls inside, stop() waits for them
    volatile bool fOnline;
    bool fOpen;
};

#endif
