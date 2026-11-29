// PDBluetoothHID.h - HID devices fed by the Bluetooth host stack in userland, through /dev/bthid
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_BLUETOOTH_HID_H
#define PD_BLUETOOTH_HID_H

#include "IOHIDDevice.h"
#include <IOKit/IOLocks.h>
#include <sys/select.h>

#include "PDBluetoothHIDUser.h"

class PDBluetoothHIDRoot;

// one remote HID device (a HID over GATT host's report map, Bluetooth HOGP 1.0)
class PDBluetoothHIDDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(PDBluetoothHIDDevice);
public:
    bool initWith(PDBluetoothHIDRoot *root, UInt32 id, const struct pdbt_hid_create *c, OSData *descriptor);
    virtual void free(void) APPLE_KEXT_OVERRIDE;
    virtual bool handleStart(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const APPLE_KEXT_OVERRIDE;
    virtual OSString *newTransportString(void) const APPLE_KEXT_OVERRIDE;
    virtual OSString *newProductString(void) const APPLE_KEXT_OVERRIDE;
    virtual OSString *newSerialNumberString(void) const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newVendorIDNumber(void) const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newVendorIDSourceNumber(void) const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newProductIDNumber(void) const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newVersionNumber(void) const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newLocationIDNumber(void) const APPLE_KEXT_OVERRIDE;
    virtual IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType reportType,
                               IOOptionBits options) APPLE_KEXT_OVERRIDE;
    virtual IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType reportType,
                               IOOptionBits options) APPLE_KEXT_OVERRIDE;
private:
    PDBluetoothHIDRoot *fRoot;
    OSData *fDescriptor;
    UInt32 fId, fLocation;
    UInt16 fVendor, fProduct, fVersion, fVendorSource;
    char fName[64];
    char fSerial[32];
};

// owns /dev/bthid and the devices made through it
class PDBluetoothHIDRoot : public IOService {
    OSDeclareDefaultStructors(PDBluetoothHIDRoot);
public:
    enum { kOutputQueue = 8192 };

    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;

    int devOpen(void);
    int devClose(void);
    int devRead(struct uio *uio, int flags);
    int devIoctl(u_long cmd, caddr_t data);
    int devSelect(int which, void *wql, struct proc *p);
    void queueOutput(UInt32 id, UInt8 type, UInt8 reportId, const void *bytes, UInt32 len);

private:
    int create(struct pdbt_hid_create *c);
    int input(const struct pdbt_hid_input *in);
    void destroy(UInt32 id);

    IOLock *fLock;
    PDBluetoothHIDDevice *fDevices[PDBT_HID_MAX_DEVICES];
    bool fReserved[PDBT_HID_MAX_DEVICES];  // a create() starting a device in this slot
    UInt8 *fOut;
    UInt32 fOutUsed;
    struct selinfo fReadSel;
    void *fNode;
    bool fOpen;
};

#endif
