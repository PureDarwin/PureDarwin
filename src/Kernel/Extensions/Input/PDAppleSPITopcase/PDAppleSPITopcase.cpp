// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#include "PDAppleSPITopcase.h"

#include <IOKit/IOLib.h>
#include <sys/errno.h>
#include <sys/sysctl.h>

#include "PDHIDEventQueue.h"

OSDefineMetaClassAndStructors(PDAppleSPITopcase, IOService);

enum {
    kDirectionIdle = 0x00,
    kDirectionFromDevice = 0x20,
    kDirectionFromHost = 0x40,
    kDirectionNothing = 0x80,
    kDeviceKeyboard = 0x01,
    kDeviceTrackpad = 0x02,
    kDeviceInfo = 0xd0,
    kInfoDevice = 0x01,
    kInfoInterface = 0x02,
    kInfoDescriptor = 0x10,
    kKeyboardLEDReport = 0x01,
    kTrackpadModeReport = 0x02,
    kTrackpadMultitouch = 0x01,
    kBacklightReport = 0xb0,
    kBacklightMin = 32,
    kBacklightMax = 255,
    kBacklightOn = 0x01f4,
    kBacklightOff = 0x0001,
};

struct __attribute__((packed)) TopcasePacket {
    UInt8 direction;
    UInt8 device;
    UInt16 offset;
    UInt16 remaining;
    UInt16 length;
    UInt8 data[246];
    UInt16 crc;
};

struct __attribute__((packed)) TopcaseHeader {
    UInt16 type;
    UInt8 argument;
    UInt8 sequence;
    UInt16 responseLength;
    UInt16 length;
};

struct __attribute__((packed)) TopcaseDeviceInfo {
    UInt16 unknown[2];
    UInt16 devices;
    UInt16 vendor;
    UInt16 product;
    UInt16 version;
    UInt16 vendorOffset;
    UInt16 vendorLength;
    UInt16 productOffset;
    UInt16 productLength;
    UInt16 serialOffset;
    UInt16 serialLength;
};

struct __attribute__((packed)) TopcaseInterfaceInfo {
    UInt8 unknown0;
    UInt8 interface;
    UInt8 unknown1[3];
    UInt8 country;
    UInt16 maxInput;
    UInt16 maxOutput;
    UInt16 maxControl;
    UInt16 nameOffset;
    UInt16 nameLength;
};

static_assert(sizeof(TopcasePacket) == 256, "a topcase packet is 256 bytes");

static const UInt8 kBooted[4] = { 0xa0, 0x80, 0x00, 0x00 };
static const UInt8 kWriteAccepted[4] = { 0xac, 0x27, 0x68, 0xd5 };
static const UInt16 kInfoResponseLength = 0x200;
static const UInt32 kTransferPauseUs = 100;
static const UInt32 kSelectDelayUs = 10;
static const UInt32 kIdlePollMs = 20;
static const UInt32 kBusyPollMs = 8;
static const UInt32 kDrainMax = 16;
static const UInt32 kStormLimit = 50;
static const UInt32 kUnknownMessagesLogged = 20;
static const UInt32 kButtonChangesLogged = 40;
static const UInt32 kDefaultBacklight = 50;

static UInt16
infoType(UInt8 info)
{
    return (UInt16)((info << 8) | 0x20);
}

static UInt16
reportType(UInt8 device)
{
    return (UInt16)((device << 8) | 0x10);
}

static UInt16
setReportType(UInt8 device, UInt8 report)
{
    return (UInt16)((report << 8) | 0x50 | device);
}

static UInt16
crc16(const UInt8 *bytes, UInt32 length)
{
    UInt16 crc = 0;

    while (length--) {
        crc ^= *bytes++;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1) ? (UInt16)((crc >> 1) ^ 0xa001) : (UInt16)(crc >> 1);
        }
    }
    return crc;
}

static bool
readNumber(IOService *service, const char *key, UInt32 *out)
{
    OSNumber *number = OSDynamicCast(OSNumber, service->getProperty(key));

    if (number == NULL) {
        return false;
    }
    *out = number->unsigned32BitValue();
    return true;
}

static void
copyString(char *to, UInt32 size, const UInt8 *payload, UInt32 payloadSize, UInt16 offset, UInt16 length)
{
    UInt32 count = length < size - 1 ? length : size - 1;

    if ((UInt32)offset + length > payloadSize) {
        count = 0;
    }
    memcpy(to, payload + offset, count);
    to[count] = '\0';
}

static PDAppleSPITopcase *sTopcase;

static int
backlightSysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    int value = sTopcase != NULL ? (int)sTopcase->backlight() : 0;
    int error = sysctl_handle_int(oidp, &value, 0, req);

    if (error != 0 || req->newptr == USER_ADDR_NULL) {
        return error;
    }
    if (value < 0 || value > 100) {
        return EINVAL;
    }
    if (sTopcase == NULL) {
        return ENODEV;
    }
    return sTopcase->setBacklight((UInt32)value) == kIOReturnSuccess ? 0 : EIO;
}

SYSCTL_PROC(_machdep, OID_AUTO, keyboard_backlight, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, NULL, 0, backlightSysctl, "I",
            "Keyboard backlight in percent");

bool
PDAppleSPITopcase::start(IOService *provider)
{
    UInt32 adr, chipSelect, frequency, mode, wordSize;

    if (!IOService::start(provider)) {
        return false;
    }
    if (!readNumber(provider, kPDSPIControllerADR, &adr) || !readNumber(provider, kPDSPIChipSelect, &chipSelect) ||
        !readNumber(provider, kPDSPIFrequency, &frequency) || !readNumber(provider, kPDSPIMode, &mode) ||
        !readNumber(provider, kPDSPIWordSize, &wordSize)) {
        IOLog("AppleSPITopcase: %s has no SPI connection\n", provider->getName());
        return false;
    }

    OSDictionary *matching = serviceMatching("PDSPIController");
    const OSSymbol *key = OSSymbol::withCString(kPDSPIControllerADR);
    OSNumber *value = OSNumber::withNumber(adr, 32);
    IOService *service = NULL;
    if (matching != NULL && key != NULL && value != NULL) {
        propertyMatching(key, value, matching);
        service = waitForMatchingService(matching, 10ULL * kSecondScale);
    }
    OSSafeReleaseNULL(matching);
    OSSafeReleaseNULL(key);
    OSSafeReleaseNULL(value);
    fController = OSDynamicCast(PDSPIController, service);
    if (fController == NULL) {
        OSSafeReleaseNULL(service);
        IOLog("AppleSPITopcase: no SPI controller with _ADR 0x%x\n", adr);
        return false;
    }

    fChipSelect = (UInt8)chipSelect;
    if (fController->configure(fChipSelect, frequency, (UInt8)mode, (UInt8)wordSize, kSelectDelayUs) != kIOReturnSuccess) {
        IOLog("AppleSPITopcase: controller refused %u Hz, mode %u, %u-bit\n", frequency, mode, wordSize);
        return false;
    }

    fWorkLoop = IOWorkLoop::workLoop();
    fTimer = IOTimerEventSource::timerEventSource(this, &PDAppleSPITopcase::timerFired);
    fGate = IOCommandGate::commandGate(this);
    if (fWorkLoop == NULL || fTimer == NULL || fGate == NULL || fWorkLoop->addEventSource(fTimer) != kIOReturnSuccess ||
        fWorkLoop->addEventSource(fGate) != kIOReturnSuccess) {
        return false;
    }
    fTimer->setTimeoutMS(1);
    return true;
}

void
PDAppleSPITopcase::stop(IOService *provider)
{
    if (fSysctl) {
        sysctl_unregister_oid(&sysctl__machdep_keyboard_backlight);
        sTopcase = NULL;
        fSysctl = false;
    }
    if (fLEDHandler) {
        PDHIDUnregisterLEDHandler(&PDAppleSPITopcase::ledsChanged, this);
        fLEDHandler = false;
    }
    if (fWorkLoop != NULL) {
        if (fInterrupt != NULL) {
            fInterrupt->disable();
            fWorkLoop->removeEventSource(fInterrupt);
        }
        if (fTimer != NULL) {
            fTimer->cancelTimeout();
            fWorkLoop->removeEventSource(fTimer);
        }
        if (fGate != NULL) {
            fWorkLoop->removeEventSource(fGate);
        }
    }
    // after the timer is gone, which publishes them
    if (fKeyboardNode) {
        PDHIDUnpublishKeyboardDevice();
        fKeyboardNode = false;
    }
    if (fMouseNode) {
        PDHIDUnpublishMouseDevice();
        fMouseNode = false;
    }
    IOService::stop(provider);
}

void
PDAppleSPITopcase::free(void)
{
    for (int i = 0; i < kInterfaces; i++) {
        OSSafeReleaseNULL(fInterfaces[i].hid);
    }
    OSSafeReleaseNULL(fInterrupt);
    OSSafeReleaseNULL(fGate);
    OSSafeReleaseNULL(fTimer);
    OSSafeReleaseNULL(fWorkLoop);
    OSSafeReleaseNULL(fController);
    IOService::free();
}

IOWorkLoop *
PDAppleSPITopcase::getWorkLoop(void) const
{
    return fWorkLoop;
}

void
PDAppleSPITopcase::timerFired(OSObject *owner, IOTimerEventSource *sender)
{
    PDAppleSPITopcase *self = OSDynamicCast(PDAppleSPITopcase, owner);

    if (self == NULL) {
        return;
    }
    if (!self->fUp) {
        self->fUp = true;
        self->bringUp();
        self->switchTrackpadMode();
        self->publishDevices();
        if (self->startInterrupt()) {
            return;
        }
        self->fPolling = true;
        IOLog("AppleSPITopcase: polling every %u ms\n", kIdlePollMs);
    }
    if (self->fPolling) {
        sender->setTimeoutMS(self->drain() > 0 ? kBusyPollMs : kIdlePollMs);
    }
}

void
PDAppleSPITopcase::interruptOccurred(OSObject *owner, IOInterruptEventSource *sender, int)
{
    PDAppleSPITopcase *self = OSDynamicCast(PDAppleSPITopcase, owner);

    if (self == NULL) {
        return;
    }
    UInt32 packets = self->drain();
    self->evaluate("CLRB", NULL, NULL);
    if (packets > 0) {
        self->fEmptyInterrupts = 0;
        return;
    }
    if (++self->fEmptyInterrupts < kStormLimit) {
        return;
    }
    IOLog("AppleSPITopcase: %u interrupts in a row without data, polling instead\n", self->fEmptyInterrupts);
    sender->disable();
    self->fPolling = true;
    self->fTimer->setTimeoutMS(1);
}

void
PDAppleSPITopcase::ledsChanged(void *target, UInt8 leds)
{
    PDAppleSPITopcase *self = (PDAppleSPITopcase *)target;

    self->fGate->runAction(&PDAppleSPITopcase::setLEDs, &leds);
}

IOReturn
PDAppleSPITopcase::setLEDs(OSObject *owner, void *leds, void *, void *, void *)
{
    PDAppleSPITopcase *self = OSDynamicCast(PDAppleSPITopcase, owner);
    const UInt8 report[2] = { kKeyboardLEDReport, (UInt8)(*(const UInt8 *)leds & 0x1f) };

    if (self == NULL) {
        return kIOReturnBadArgument;
    }
    if (!self->send(kDeviceKeyboard, setReportType(kDeviceKeyboard, kKeyboardLEDReport), 0, report, sizeof(report),
                    sizeof(report))) {
        return kIOReturnIOError;
    }
    return kIOReturnSuccess;
}

IOReturn
PDAppleSPITopcase::setBacklight(UInt32 percent)
{
    return fGate->runAction(&PDAppleSPITopcase::setBacklightGated, &percent);
}

IOReturn
PDAppleSPITopcase::setBacklightGated(OSObject *owner, void *percent, void *, void *, void *)
{
    PDAppleSPITopcase *self = OSDynamicCast(PDAppleSPITopcase, owner);
    UInt32 value = *(const UInt32 *)percent;
    UInt16 level = value == 0 ? 0 : (UInt16)(kBacklightMin + (kBacklightMax - kBacklightMin) * value / 100);
    UInt16 status = level != 0 ? kBacklightOn : kBacklightOff;
    const UInt8 report[6] = { kBacklightReport, kDeviceKeyboard, (UInt8)level, (UInt8)(level >> 8), (UInt8)status,
                              (UInt8)(status >> 8) };

    if (self == NULL) {
        return kIOReturnBadArgument;
    }
    if (!self->send(kDeviceKeyboard, setReportType(kDeviceKeyboard, kBacklightReport), 0, report, sizeof(report),
                    sizeof(report))) {
        return kIOReturnIOError;
    }
    self->fBacklight = value;
    return kIOReturnSuccess;
}

bool
PDAppleSPITopcase::evaluate(const char *method, const UInt64 *argument, UInt64 *result)
{
    return getProvider()->callPlatformFunction(kPDACPIEvaluate, false, (void *)method,
                                               (void *)const_cast<UInt64 *>(argument), result, NULL) == kIOReturnSuccess;
}

void
PDAppleSPITopcase::bringUp(void)
{
    UInt64 linkOn = 0;
    const UInt64 off = 0;
    const UInt64 on = 1;

    if (evaluate("SIST", NULL, &linkOn) && linkOn != 0) {
        evaluate("SIEN", &off, NULL);
        IOSleep(1);
    }
    evaluate("SIEN", &on, NULL);
    IOSleep(1);
    for (int tries = 0; tries < 100 && !fBooted; tries++) {
        if (readPacket() != kReadPacket) {
            IOSleep(10);
        }
    }
    if (!fBooted) {
        IOLog("AppleSPITopcase: no boot packet in 1 s\n");
    }

    IOSleep(2);
    drain();
    send(kDeviceInfo, infoType(kInfoDevice), kInfoDevice, NULL, 0, kInfoResponseLength);
    for (UInt8 device = kDeviceKeyboard; device <= kDeviceTrackpad; device++) {
        send(kDeviceInfo, infoType(kInfoInterface), device, NULL, 0, kInfoResponseLength);
        send(kDeviceInfo, infoType(kInfoDescriptor), device, NULL, 0, kInfoResponseLength);
    }
}

void
PDAppleSPITopcase::switchTrackpadMode(void)
{
    const UInt8 report[2] = { kTrackpadModeReport, kTrackpadMultitouch };

    if (interfaceFor(kDeviceTrackpad)->descriptorLength == 0) {
        return;
    }
    fMultitouch = send(kDeviceTrackpad, setReportType(kDeviceTrackpad, kTrackpadModeReport), 0, report, sizeof(report),
                       sizeof(report));
    IOLog("AppleSPITopcase: trackpad %s\n", fMultitouch ? "in multitouch mode" : "stays in boot mouse mode");
}

void
PDAppleSPITopcase::publishDevices(void)
{
    for (UInt8 device = kDeviceKeyboard; device <= kDeviceTrackpad; device++) {
        Interface *iface = interfaceFor(device);
        if (iface->descriptorLength == 0) {
            IOLog("AppleSPITopcase: device %u has no report descriptor\n", device);
            continue;
        }
        const UInt8 *descriptor = iface->descriptor;
        UInt32 descriptorLength = iface->descriptorLength;
        if (device == kDeviceTrackpad && fMultitouch) {
            descriptor = PDTopcaseTrackpad::descriptor(&descriptorLength);
        }
        PDAppleSPITopcaseHID *hid = PDAppleSPITopcaseHID::withInterface(device, iface->country, descriptor,
                                                                          descriptorLength, &fInfo);
        if (hid == NULL || !hid->attach(this)) {
            OSSafeReleaseNULL(hid);
            continue;
        }
        if (!hid->start(this)) {
            IOLog("AppleSPITopcase: device %u did not start as a HID device\n", device);
            hid->detach(this);
            hid->release();
            continue;
        }
        iface->hid = hid;
        IOLog("AppleSPITopcase: device %u \"%s\" published\n", device, iface->name);
    }
    if (interfaceFor(kDeviceKeyboard)->hid != NULL) {
        PDHIDPublishKeyboardDevice();
        fKeyboardNode = true;
        fLEDHandler = PDHIDRegisterLEDHandler(&PDAppleSPITopcase::ledsChanged, this);
        setBacklight(kDefaultBacklight);
        sTopcase = this;
        sysctl_register_oid(&sysctl__machdep_keyboard_backlight);
        fSysctl = true;
    }
    if (interfaceFor(kDeviceTrackpad)->hid != NULL) {
        PDHIDPublishMouseDevice();
        fMouseNode = true;
    }
}

bool
PDAppleSPITopcase::startInterrupt(void)
{
    IOService *provider = getProvider();

    if (provider->getProperty("IOInterruptSpecifiers") == NULL) {
        IOLog("AppleSPITopcase: %s has no interrupt\n", provider->getName());
        return false;
    }
    fInterrupt = IOInterruptEventSource::interruptEventSource(this, &PDAppleSPITopcase::interruptOccurred, provider, 0);
    if (fInterrupt == NULL || fWorkLoop->addEventSource(fInterrupt) != kIOReturnSuccess) {
        OSSafeReleaseNULL(fInterrupt);
        IOLog("AppleSPITopcase: interrupt setup failed\n");
        return false;
    }
    drain();
    evaluate("CLRB", NULL, NULL);
    fInterrupt->enable();
    IOLog("AppleSPITopcase: reading on interrupt\n");
    return true;
}

UInt32
PDAppleSPITopcase::drain(void)
{
    UInt32 packets = 0;

    while (packets < kDrainMax && readPacket() == kReadPacket) {
        packets++;
    }
    return packets;
}

bool
PDAppleSPITopcase::send(UInt8 device, UInt16 type, UInt8 argument, const UInt8 *payload, UInt16 length,
                         UInt16 responseLength)
{
    TopcasePacket *packet = (TopcasePacket *)fTx;
    TopcaseHeader *header = (TopcaseHeader *)packet->data;
    UInt8 status[4] = { 0 };
    UInt16 crc;
    IOReturn ret;

    if (sizeof(*header) + length + sizeof(crc) > sizeof(packet->data)) {
        return false;
    }
    bzero(fTx, sizeof(fTx));
    packet->direction = kDirectionFromHost;
    packet->device = device;
    packet->length = (UInt16)(sizeof(*header) + length + sizeof(crc));
    header->type = type;
    header->argument = argument;
    header->sequence = fSequence++;
    header->responseLength = responseLength;
    header->length = length;
    if (length > 0) {
        memcpy(packet->data + sizeof(*header), payload, length);
    }
    crc = crc16(packet->data, sizeof(*header) + length);
    memcpy(packet->data + sizeof(*header) + length, &crc, sizeof(crc));
    packet->crc = crc16(fTx, kPacketSize - 2);

    ret = fController->transfer(fChipSelect, fTx, NULL, kPacketSize, kPDSPIKeepSelected);
    IODelay(kTransferPauseUs);
    if (ret == kIOReturnSuccess) {
        ret = fController->transfer(fChipSelect, NULL, status, sizeof(status));
        IODelay(kTransferPauseUs);
    }
    if (ret != kIOReturnSuccess || memcmp(status, kWriteAccepted, sizeof(status)) != 0) {
        IOLog("AppleSPITopcase: message 0x%04x/%u to device %u not accepted (0x%x), status %02x %02x %02x %02x\n",
              type, argument, device, ret, status[0], status[1], status[2], status[3]);
        return false;
    }

    fReplied = false;
    for (int tries = 0; tries < 50 && !fReplied; tries++) {
        if (readPacket() != kReadPacket) {
            IOSleep(1);
        }
    }
    if (!fReplied) {
        IOLog("AppleSPITopcase: no reply to message 0x%04x/%u to device %u\n", type, argument, device);
    }
    return fReplied;
}

PDAppleSPITopcase::Read
PDAppleSPITopcase::readPacket(void)
{
    const TopcasePacket *packet = (const TopcasePacket *)fRx;
    IOReturn ret = fController->transfer(fChipSelect, NULL, fRx, kPacketSize);

    IODelay(kTransferPauseUs);
    if (ret != kIOReturnSuccess) {
        problem("SPI transfer failed");
        return kReadError;
    }
    if (packet->crc != crc16(fRx, kPacketSize - 2)) {
        problem("packet with a bad checksum");
        return kReadError;
    }
    if (packet->direction == kDirectionNothing || packet->direction == kDirectionIdle) {
        return kReadNothing;
    }
    handlePacket();
    return kReadPacket;
}

void
PDAppleSPITopcase::handlePacket(void)
{
    const TopcasePacket *packet = (const TopcasePacket *)fRx;
    const UInt8 *message = packet->data;
    UInt32 length = packet->length;

    if (packet->direction != kDirectionFromDevice && packet->direction != kDirectionFromHost) {
        problem("packet with an unknown direction");
        return;
    }
    if (length > sizeof(packet->data)) {
        problem("packet longer than its data");
        return;
    }
    if (packet->direction == kDirectionFromDevice && packet->device == kDeviceInfo && length == sizeof(kBooted) &&
        memcmp(packet->data, kBooted, sizeof(kBooted)) == 0) {
        fBooted = true;
        IOLog("AppleSPITopcase: boot packet\n");
        return;
    }
    if (packet->offset != 0 || packet->remaining != 0) {
        if (packet->offset != fMessageLength || (UInt32)packet->offset + packet->remaining + length > sizeof(fMessage)) {
            fMessageLength = 0;
            problem("message part out of order");
            return;
        }
        memcpy(fMessage + packet->offset, packet->data, length);
        fMessageLength += length;
        if (packet->remaining != 0) {
            return;
        }
        message = fMessage;
        length = fMessageLength;
    }
    fMessageLength = 0;
    handleMessage(packet->device, packet->direction, message, length);
}

void
PDAppleSPITopcase::handleMessage(UInt8 device, UInt8 direction, const UInt8 *message, UInt32 length)
{
    const TopcaseHeader *header = (const TopcaseHeader *)message;
    Interface *iface;
    UInt16 crc;

    if (length < sizeof(*header) + sizeof(crc) || header->length + sizeof(*header) + sizeof(crc) != length) {
        problem("message with a wrong length");
        return;
    }
    memcpy(&crc, message + length - sizeof(crc), sizeof(crc));
    if (crc != crc16(message, length - sizeof(crc))) {
        problem("message with a bad checksum");
        return;
    }
    if (direction == kDirectionFromHost) {
        fReplied = true;
    }

    const UInt8 *payload = message + sizeof(*header);
    UInt32 size = header->length;
    if (device == kDeviceTrackpad && header->type == reportType(device) && fMultitouch) {
        handleTrackpad(payload, size);
    } else if ((device == kDeviceKeyboard || device == kDeviceTrackpad) && header->type == reportType(device)) {
        iface = interfaceFor(device);
        if (iface->hid != NULL) {
            iface->hid->input(payload, size);
        }
    } else if (device == kDeviceInfo && header->type == infoType(kInfoDevice) && size >= sizeof(TopcaseDeviceInfo)) {
        const TopcaseDeviceInfo *info = (const TopcaseDeviceInfo *)payload;
        fInfo.vendor = info->vendor;
        fInfo.product = info->product;
        fInfo.version = info->version;
        copyString(fInfo.manufacturer, sizeof(fInfo.manufacturer), payload, size, info->vendorOffset, info->vendorLength);
        copyString(fInfo.productName, sizeof(fInfo.productName), payload, size, info->productOffset,
                   info->productLength);
        copyString(fInfo.serial, sizeof(fInfo.serial), payload, size, info->serialOffset, info->serialLength);
        IOLog("AppleSPITopcase: %s %s, vendor 0x%04x, product 0x%04x, version 0x%04x\n", fInfo.manufacturer,
              fInfo.productName, fInfo.vendor, fInfo.product, fInfo.version);
    } else if (device == kDeviceInfo && header->type == infoType(kInfoInterface) &&
               size >= sizeof(TopcaseInterfaceInfo) && (iface = interfaceFor(header->argument)) != NULL) {
        const TopcaseInterfaceInfo *info = (const TopcaseInterfaceInfo *)payload;
        iface->country = info->country;
        copyString(iface->name, sizeof(iface->name), payload, size, info->nameOffset, info->nameLength);
    } else if (device == kDeviceInfo && header->type == infoType(kInfoDescriptor) &&
               (iface = interfaceFor(header->argument)) != NULL) {
        if (size > sizeof(iface->descriptor)) {
            problem("report descriptor too long");
            return;
        }
        memcpy(iface->descriptor, payload, size);
        iface->descriptorLength = size;
    } else if (!(direction == kDirectionFromHost && (header->type & 0xf0) == 0x50) &&
               ++fUnknownMessages <= kUnknownMessagesLogged) {
        char what[64];
        snprintf(what, sizeof(what), "device 0x%02x type 0x%04x argument 0x%02x", device, header->type,
                 header->argument);
        logHex(what, payload, size);
    }
}

void
PDAppleSPITopcase::handleTrackpad(const UInt8 *payload, UInt32 size)
{
    PDAppleSPITopcaseHID *hid = interfaceFor(kDeviceTrackpad)->hid;
    UInt8 reports[PDTopcaseTrackpad::kMaxReports][PDTopcaseTrackpad::kReportLength];
    char what[32];

    if (!PDTopcaseTrackpad::isFrame(size)) {
        if (++fOtherTrackpadReports <= kUnknownMessagesLogged) {
            snprintf(what, sizeof(what), "trackpad report of %u bytes", size);
            logHex(what, payload, size < 64 ? size : 64);
        }
        return;
    }
    UInt32 count = fTrackpad.convert(payload, size, reports);
    for (UInt32 i = 0; i < count; i++) {
        if (reports[i][1] != fLastButtons && ++fButtonChanges <= kButtonChangesLogged) {
            IOLog("AppleSPITopcase: trackpad buttons 0x%x, %u fingers of %u\n", reports[i][1], fTrackpad.fingers(),
                  payload[30]);
        }
        fLastButtons = reports[i][1];
        if (hid != NULL) {
            hid->input(reports[i], sizeof(reports[i]));
        }
    }
}

PDAppleSPITopcase::Interface *
PDAppleSPITopcase::interfaceFor(UInt8 device)
{
    return device >= kDeviceKeyboard && device <= kInterfaces ? &fInterfaces[device - kDeviceKeyboard] : NULL;
}

void
PDAppleSPITopcase::problem(const char *what)
{
    fProblems++;
    if (fProblems <= 10 || fProblems % 100 == 0) {
        IOLog("AppleSPITopcase: %s, %u problems so far\n", what, fProblems);
        logHex("raw packet", fRx, 16);
    }
}

void
PDAppleSPITopcase::logHex(const char *what, const UInt8 *bytes, UInt32 length)
{
    char line[3 * 32 + 1];

    if (length == 0) {
        IOLog("AppleSPITopcase: %s: empty\n", what);
        return;
    }
    for (UInt32 at = 0; at < length; at += 32) {
        UInt32 count = length - at < 32 ? length - at : 32;
        for (UInt32 i = 0; i < count; i++) {
            snprintf(line + 3 * i, 4, "%02x ", bytes[at + i]);
        }
        line[3 * count - 1] = '\0';
        IOLog("AppleSPITopcase: %s +%u: %s\n", what, at, line);
    }
}
