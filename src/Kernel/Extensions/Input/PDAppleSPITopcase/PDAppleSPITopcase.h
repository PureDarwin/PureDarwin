// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#ifndef PD_APPLE_SPI_TOPCASE_H
#define PD_APPLE_SPI_TOPCASE_H

#include <IOKit/IOCommandGate.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOService.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>

#include "PDAppleSPITopcaseHID.h"
#include "PDSPIController.h"
#include "PDTopcaseTrackpad.h"

class PDAppleSPITopcase : public IOService {
    OSDeclareDefaultStructors(PDAppleSPITopcase);

public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;
    virtual IOWorkLoop *getWorkLoop(void) const APPLE_KEXT_OVERRIDE;
    IOReturn setBacklight(UInt32 percent);
    UInt32 backlight(void) const { return fBacklight; }

private:
    enum { kPacketSize = 256, kPacketDataSize = 246, kMessageSize = 2 * kPacketDataSize, kInterfaces = 2 };
    enum Read { kReadNothing, kReadPacket, kReadError };

    struct Interface {
        UInt8 country;
        char name[32];
        UInt32 descriptorLength;
        UInt8 descriptor[kMessageSize];
        PDAppleSPITopcaseHID *hid;
    };

    static void timerFired(OSObject *owner, IOTimerEventSource *sender);
    static void interruptOccurred(OSObject *owner, IOInterruptEventSource *sender, int count);
    static void ledsChanged(void *target, UInt8 leds);
    static IOReturn setLEDs(OSObject *owner, void *leds, void *, void *, void *);
    static IOReturn setBacklightGated(OSObject *owner, void *percent, void *, void *, void *);
    bool evaluate(const char *method, const UInt64 *argument, UInt64 *result);
    void bringUp(void);
    void switchTrackpadMode(void);
    void publishDevices(void);
    bool startInterrupt(void);
    UInt32 drain(void);
    bool send(UInt8 device, UInt16 type, UInt8 argument, const UInt8 *payload, UInt16 length, UInt16 responseLength);
    Read readPacket(void);
    void handlePacket(void);
    void handleMessage(UInt8 device, UInt8 direction, const UInt8 *message, UInt32 length);
    void handleTrackpad(const UInt8 *payload, UInt32 size);
    Interface *interfaceFor(UInt8 device);
    void problem(const char *what);
    void logHex(const char *what, const UInt8 *bytes, UInt32 length);

    PDSPIController *fController;
    IOWorkLoop *fWorkLoop;
    IOTimerEventSource *fTimer;
    IOInterruptEventSource *fInterrupt;
    IOCommandGate *fGate;
    PDTopcaseInfo fInfo;
    PDTopcaseTrackpad fTrackpad;
    Interface fInterfaces[kInterfaces];
    UInt8 fChipSelect;
    UInt8 fLastButtons;
    UInt8 fSequence;
    bool fUp;
    bool fBooted;
    bool fReplied;
    bool fPolling;
    bool fLEDHandler;
    bool fMultitouch;
    bool fSysctl;
    bool fKeyboardNode;
    bool fMouseNode;
    UInt32 fBacklight;
    UInt32 fEmptyInterrupts;
    UInt32 fProblems;
    UInt32 fUnknownMessages;
    UInt32 fButtonChanges;
    UInt32 fOtherTrackpadReports;
    UInt32 fMessageLength;
    UInt8 fMessage[kMessageSize];
    UInt8 fTx[kPacketSize];
    UInt8 fRx[kPacketSize];
};

#endif
