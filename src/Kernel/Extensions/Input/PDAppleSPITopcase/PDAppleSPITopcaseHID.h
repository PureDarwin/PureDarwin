// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#ifndef PD_APPLE_SPI_TOPCASE_HID_H
#define PD_APPLE_SPI_TOPCASE_HID_H

#include <IOKit/IOBufferMemoryDescriptor.h>

#include "IOHIDDevice.h"

struct PDTopcaseInfo {
    UInt16 vendor;
    UInt16 product;
    UInt16 version;
    char manufacturer[64];
    char productName[64];
    char serial[64];
};

class PDAppleSPITopcaseHID : public IOHIDDevice {
    OSDeclareDefaultStructors(PDAppleSPITopcaseHID);

public:
    static PDAppleSPITopcaseHID *withInterface(UInt8 device, UInt8 country, const UInt8 *descriptor, UInt32 length,
                                                const PDTopcaseInfo *info);
    void input(const UInt8 *report, UInt32 length);

    virtual bool handleStart(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;
    virtual IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const APPLE_KEXT_OVERRIDE;
    virtual OSString *newTransportString() const APPLE_KEXT_OVERRIDE;
    virtual OSString *newManufacturerString() const APPLE_KEXT_OVERRIDE;
    virtual OSString *newProductString() const APPLE_KEXT_OVERRIDE;
    virtual OSString *newSerialNumberString() const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newVendorIDNumber() const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newProductIDNumber() const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newVersionNumber() const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newCountryCodeNumber() const APPLE_KEXT_OVERRIDE;
    virtual OSNumber *newLocationIDNumber() const APPLE_KEXT_OVERRIDE;

private:
    PDTopcaseInfo fInfo;
    UInt8 fDevice;
    UInt8 fCountry;
    OSData *fDescriptor;
    IOBufferMemoryDescriptor *fReport;
};

#endif
