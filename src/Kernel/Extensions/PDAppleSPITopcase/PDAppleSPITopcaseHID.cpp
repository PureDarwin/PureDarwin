// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#include "PDAppleSPITopcaseHID.h"

OSDefineMetaClassAndStructors(PDAppleSPITopcaseHID, IOHIDDevice);

static const UInt32 kMaxReport = 512;
static const UInt32 kLocationBase = 0x53504900;

PDAppleSPITopcaseHID *
PDAppleSPITopcaseHID::withInterface(UInt8 device, UInt8 country, const UInt8 *descriptor, UInt32 length,
                                     const PDTopcaseInfo *info)
{
    PDAppleSPITopcaseHID *hid = OSTypeAlloc(PDAppleSPITopcaseHID);

    if (hid == NULL || !hid->init()) {
        OSSafeReleaseNULL(hid);
        return NULL;
    }
    hid->fDevice = device;
    hid->fCountry = country;
    hid->fInfo = *info;
    hid->fDescriptor = OSData::withBytes(descriptor, length);
    hid->fReport = IOBufferMemoryDescriptor::withCapacity(kMaxReport, kIODirectionNone);
    if (hid->fDescriptor == NULL || hid->fReport == NULL) {
        OSSafeReleaseNULL(hid);
    }
    return hid;
}

void
PDAppleSPITopcaseHID::free(void)
{
    OSSafeReleaseNULL(fDescriptor);
    OSSafeReleaseNULL(fReport);
    IOHIDDevice::free();
}

bool
PDAppleSPITopcaseHID::handleStart(IOService *provider)
{
    if (!IOHIDDevice::handleStart(provider)) {
        return false;
    }
    setProperty("HIDDefaultBehavior", kOSBooleanTrue);
    return true;
}

void
PDAppleSPITopcaseHID::input(const UInt8 *report, UInt32 length)
{
    if (length == 0 || length > kMaxReport) {
        return;
    }
    memcpy(fReport->getBytesNoCopy(), report, length);
    fReport->setLength(length);
    handleReport(fReport, kIOHIDReportTypeInput);
}

IOReturn
PDAppleSPITopcaseHID::newReportDescriptor(IOMemoryDescriptor **descriptor) const
{
    *descriptor = IOBufferMemoryDescriptor::withBytes(fDescriptor->getBytesNoCopy(), fDescriptor->getLength(),
                                                      kIODirectionNone);
    return *descriptor != NULL ? kIOReturnSuccess : kIOReturnNoMemory;
}

OSString *
PDAppleSPITopcaseHID::newTransportString() const
{
    return OSString::withCString("SPI");
}

OSString *
PDAppleSPITopcaseHID::newManufacturerString() const
{
    return OSString::withCString(fInfo.manufacturer);
}

OSString *
PDAppleSPITopcaseHID::newProductString() const
{
    return OSString::withCString(fInfo.productName);
}

OSString *
PDAppleSPITopcaseHID::newSerialNumberString() const
{
    return OSString::withCString(fInfo.serial);
}

OSNumber *
PDAppleSPITopcaseHID::newVendorIDNumber() const
{
    return OSNumber::withNumber(fInfo.vendor, 32);
}

OSNumber *
PDAppleSPITopcaseHID::newProductIDNumber() const
{
    return OSNumber::withNumber(fInfo.product, 32);
}

OSNumber *
PDAppleSPITopcaseHID::newVersionNumber() const
{
    return OSNumber::withNumber(fInfo.version, 32);
}

OSNumber *
PDAppleSPITopcaseHID::newCountryCodeNumber() const
{
    return OSNumber::withNumber(fCountry, 32);
}

OSNumber *
PDAppleSPITopcaseHID::newLocationIDNumber() const
{
    return OSNumber::withNumber(kLocationBase | fDevice, 32);
}
