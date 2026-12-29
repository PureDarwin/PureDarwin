// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Windows Precision Touchpad HID driver (Microsoft Precision Touchpad Implementation Guide,
// Required HID Top-Level Collections: Touch Pad 0x0D/0x05 and Configuration 0x0D/0x0E).

#ifndef _PD_PRECISION_TOUCHPAD_H
#define _PD_PRECISION_TOUCHPAD_H

#include <IOKit/IOService.h>
#include <IOKit/hid/IOHIDElement.h>
#include <IOKit/hid/IOHIDInterface.h>

class PDPrecisionTouchpad : public IOService {
    OSDeclareDefaultStructors(PDPrecisionTouchpad);

public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual bool didTerminate(IOService *provider, IOOptionBits options, bool *defer) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void free(void) APPLE_KEXT_OVERRIDE;

private:
    enum {
        kMaxSlots = 10,
        kMaxContacts = 10,
    };

    struct ContactSlot {
        IOHIDElement *parent;
        IOHIDElement *confidence;
        IOHIDElement *tip;
        IOHIDElement *contactId;
        IOHIDElement *x;
        IOHIDElement *y;
    };

    struct Contact {
        UInt32 id;
        SInt32 x;   // 0.01 mm units
        SInt32 y;   // 0.01 mm units
    };

    static void handleReportAction(OSObject *target, AbsoluteTime timestamp,
                                   IOMemoryDescriptor *report, IOHIDReportType type,
                                   UInt32 reportID, void *refcon);

    bool parseElements(void);
    void enablePrecisionMode(void);
    void handleReport(uint64_t timestamp, UInt32 reportID);
    void processFrame(void);
    bool findPrevContact(UInt32 id, SInt32 *outX, SInt32 *outY) const;
    void pushMotion(UInt8 buttons, SInt32 dx, SInt32 dy, SInt32 wheel);
    SInt32 scaleAxis(SInt32 value, SInt32 logMin, SInt32 logMax, SInt32 physSize) const;

    IOHIDInterface *fInterface;
    bool fOpened;
    bool fMousePublished;
    UInt8 fMouseIndex;

    // Configuration feature elements (Usage Page 0x0D, Usage 0x0E)
    IOHIDElement *fInputModeElement;
    IOHIDElement *fSurfaceSwitchElement;
    IOHIDElement *fButtonSwitchElement;

    // Touch Pad input elements (Usage Page 0x0D, Usage 0x05)
    UInt32 fTouchpadReportID;
    ContactSlot fSlots[kMaxSlots];
    UInt32 fSlotCount;
    IOHIDElement *fContactCountElement;
    IOHIDElement *fButtonElement;

    // Coordinate scaling to 0.01 mm
    SInt32 fLogMinX, fLogMaxX;
    SInt32 fLogMinY, fLogMaxY;
    SInt32 fPhysWidth;   // 0.01 mm
    SInt32 fPhysHeight;  // 0.01 mm

    // Hybrid multi-packet frame accumulator
    Contact fFrameContacts[kMaxContacts];
    UInt32 fFrameReceived;
    UInt32 fFrameExpected;
    UInt32 fFrameSeenSlots;
    bool fFrameButton;
    uint64_t fFrameStartTime;
    uint64_t fHybridTimeoutAbs;

    // Previous frame contacts (keyed by Contact ID)
    Contact fPrevContacts[kMaxContacts];
    UInt32 fPrevFingers;
    SInt32 fLastCentroidY;
    SInt32 fRemX;
    SInt32 fRemY;
    SInt32 fRemScroll;

    uint64_t fTouchStartTime;
    uint64_t fTapTimeoutAbs;
    SInt32 fTouchTravel;
    UInt32 fMostFingers;
    bool fTouchClicked;
    bool fPrevPhysicalButton;
    UInt8 fButtons;

    bool fPostMultiUnlocked;
    bool fPostMultiAnchored;
    UInt32 fPostMultiContactId;
    SInt32 fPostMultiAnchorX;
    SInt32 fPostMultiAnchorY;
};

#endif
