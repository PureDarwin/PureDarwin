// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Windows Precision Touchpad HID driver.
// Reference: Microsoft Windows Precision Touchpad Implementation Guide
// (HID Usage Page 0x0D Digitizers: Touch Pad 0x05, Configuration 0x0E,
//  Finger 0x22, Tip Switch 0x42, Confidence 0x47, Contact Identifier 0x51,
//  Input Mode 0x52 = 0x03, Contact Count 0x54, Surface Switch 0x57, Button Switch 0x58).

#include "PDPrecisionTouchpad.h"

#include <IOKit/IOLib.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#include <kern/clock.h>

#include "PDHIDEventQueue.h"

#define super IOService
OSDefineMetaClassAndStructors(PDPrecisionTouchpad, IOService);

enum {
    kPTPInputModeTouchpad = 0x03,

    // Usage values on Digitizer page (0x0D) not defined in older IOHIDUsageTables.h
    kUsageDigTouchPad = 0x05,
    kUsageDigConfiguration = 0x0E,
    kUsageDigFinger = 0x22,
    kUsageDigTipSwitch = 0x42,
    kUsageDigConfidence = 0x47,
    kUsageDigContactID = 0x51,
    kUsageDigInputMode = 0x52,
    kUsageDigContactCount = 0x54,
    kUsageDigSurfaceSwitch = 0x57,
    kUsageDigButtonSwitch = 0x58,

    kLeftButton = 0x01,
    kRightButton = 0x02,
    kMiddleButton = 0x04,
};

// Tuning constants in physical 0.01 mm units (100 = 1 mm)
static const SInt32 kDefaultPhysWidth = 10000;   // 100.0 mm
static const SInt32 kDefaultPhysHeight = 6500;   //  65.0 mm
static const SInt32 kMinPhysSize = 2000;         //  20.0 mm
static const SInt32 kMaxPhysSize = 30000;        // 300.0 mm
static const SInt32 kPointerDivisor = 15;        // ~6.7 counts/mm (matches neuswc ACCEL_V0=0.25 counts/ms)
static const SInt32 kScrollDivisor = 100;        // 1 scroll tick per 1.0 mm
static const SInt32 kJumpLimit = 2000;           // 20.0 mm jump guard
static const SInt32 kTapMaxTravel = 300;         //  3.0 mm max finger travel for tap
static const SInt32 kPostMultiMoveThreshold = 300; // 3.0 mm before a lone finger moves after 2+ fingers
static const UInt32 kTapMaxDurationMs = 200;
static const UInt32 kHybridTimeoutMs = 50;

static SInt32
stepRemainder(SInt32 *remainder, SInt32 delta, SInt32 divisor)
{
    SInt32 total = *remainder + delta;
    SInt32 out = total / divisor;

    *remainder = total - out * divisor;
    return out;
}

static SInt32
absS32(SInt32 v)
{
    return v < 0 ? -v : v;
}

// Compute physical span in 0.01 mm units from HID Unit and Unit Exponent (HID 1.11, 6.2.2.7).
static SInt32
physicalSize01mm(IOHIDElement *element, SInt32 fallback)
{
    SInt32 physMin = (SInt32)element->getPhysicalMin();
    SInt32 physMax = (SInt32)element->getPhysicalMax();
    UInt32 unit = element->getUnit();
    SInt32 exp = (SInt32)(element->getUnitExponent() & 0x0f);
    SInt64 span = (SInt64)physMax - (SInt64)physMin;
    SInt64 base;

    if (span <= 0) {
        return fallback;
    }
    if (exp >= 8) {
        exp -= 16;
    }
    // HID 1.11 6.2.2.7: nibble 0 is the unit system, nibble 1 is the length exponent (must be 1)
    if ((unit & ~0xffU) != 0) {
        return fallback;
    }
    switch (unit & 0xff) {
    case 0x11:  // SI linear: centimeters (1 cm = 1000 * 0.01 mm)
        base = 1000;
        break;
    case 0x13:  // English linear: inches (1 in = 2540 * 0.01 mm)
        base = 2540;
        break;
    default:
        return fallback;
    }
    SInt64 result = span * base;
    while (exp > 0 && result < 100000000LL) {
        result *= 10;
        exp--;
    }
    while (exp < 0) {
        result /= 10;
        exp++;
    }
    if (result < kMinPhysSize || result > kMaxPhysSize) {
        return fallback;
    }
    return (SInt32)result;
}

static bool
hasAncestorUsage(IOHIDElement *element, UInt32 usagePage, UInt32 usage)
{
    for (IOHIDElement *p = element->getParentElement(); p != NULL; p = p->getParentElement()) {
        if (p->getUsagePage() == usagePage && p->getUsage() == usage) {
            return true;
        }
    }
    return false;
}

static IOHIDElement *
findAncestorUsage(IOHIDElement *element, UInt32 usagePage, UInt32 usage)
{
    for (IOHIDElement *p = element->getParentElement(); p != NULL; p = p->getParentElement()) {
        if (p->getUsagePage() == usagePage && p->getUsage() == usage) {
            return p;
        }
    }
    return NULL;
}

bool
PDPrecisionTouchpad::parseElements(void)
{
    OSArray *elements = fInterface->createMatchingElements();

    if (elements == NULL) {
        return false;
    }

    for (unsigned int i = 0; i < elements->getCount(); i++) {
        IOHIDElement *el = OSDynamicCast(IOHIDElement, elements->getObject(i));
        if (el == NULL) {
            continue;
        }
        IOHIDElementType type = el->getType();
        UInt32 page = el->getUsagePage();
        UInt32 usage = el->getUsage();

        if (type == kIOHIDElementTypeFeature) {
            if (page == kHIDPage_Digitizer && usage == kUsageDigInputMode &&
                hasAncestorUsage(el, kHIDPage_Digitizer, kUsageDigConfiguration)) {
                OSSafeReleaseNULL(fInputModeElement);
                fInputModeElement = el;
                fInputModeElement->retain();
            } else if (page == kHIDPage_Digitizer && usage == kUsageDigSurfaceSwitch &&
                       hasAncestorUsage(el, kHIDPage_Digitizer, kUsageDigConfiguration)) {
                OSSafeReleaseNULL(fSurfaceSwitchElement);
                fSurfaceSwitchElement = el;
                fSurfaceSwitchElement->retain();
            } else if (page == kHIDPage_Digitizer && usage == kUsageDigButtonSwitch &&
                       hasAncestorUsage(el, kHIDPage_Digitizer, kUsageDigConfiguration)) {
                OSSafeReleaseNULL(fButtonSwitchElement);
                fButtonSwitchElement = el;
                fButtonSwitchElement->retain();
            }
            continue;
        }

        if (type != kIOHIDElementTypeInput_Misc && type != kIOHIDElementTypeInput_Button &&
            type != kIOHIDElementTypeInput_Axis) {
            continue;
        }
        if (!hasAncestorUsage(el, kHIDPage_Digitizer, kUsageDigTouchPad)) {
            continue;
        }

        IOHIDElement *finger = findAncestorUsage(el, kHIDPage_Digitizer, kUsageDigFinger);
        if (finger != NULL) {
            UInt32 idx = fSlotCount;
            for (UInt32 s = 0; s < fSlotCount; s++) {
                if (fSlots[s].parent == finger) {
                    idx = s;
                    break;
                }
            }
            if (idx == fSlotCount) {
                if (fSlotCount >= kMaxSlots) {
                    continue;
                }
                fSlots[idx].parent = finger;
                fSlotCount++;
            }
            if (fTouchpadReportID == 0) {
                fTouchpadReportID = el->getReportID();
            }
            if (page == kHIDPage_Digitizer && usage == kUsageDigConfidence) {
                OSSafeReleaseNULL(fSlots[idx].confidence);
                fSlots[idx].confidence = el;
                el->retain();
            } else if (page == kHIDPage_Digitizer && usage == kUsageDigTipSwitch) {
                OSSafeReleaseNULL(fSlots[idx].tip);
                fSlots[idx].tip = el;
                el->retain();
            } else if (page == kHIDPage_Digitizer && usage == kUsageDigContactID) {
                OSSafeReleaseNULL(fSlots[idx].contactId);
                fSlots[idx].contactId = el;
                el->retain();
            } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
                OSSafeReleaseNULL(fSlots[idx].x);
                fSlots[idx].x = el;
                el->retain();
            } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
                OSSafeReleaseNULL(fSlots[idx].y);
                fSlots[idx].y = el;
                el->retain();
            }
        } else {
            if (page == kHIDPage_Digitizer && usage == kUsageDigContactCount) {
                OSSafeReleaseNULL(fContactCountElement);
                fContactCountElement = el;
                el->retain();
                if (fTouchpadReportID == 0) {
                    fTouchpadReportID = el->getReportID();
                }
            } else if (page == kHIDPage_Button && usage == 1) {
                OSSafeReleaseNULL(fButtonElement);
                fButtonElement = el;
                el->retain();
            }
        }
    }

    elements->release();

    // Compact slots to keep only complete ones (tip + X + Y)
    UInt32 valid = 0;
    for (UInt32 s = 0; s < fSlotCount; s++) {
        if (fSlots[s].tip != NULL && fSlots[s].x != NULL && fSlots[s].y != NULL) {
            if (valid != s) {
                fSlots[valid] = fSlots[s];
                bzero(&fSlots[s], sizeof(fSlots[s]));
            }
            valid++;
        } else {
            OSSafeReleaseNULL(fSlots[s].confidence);
            OSSafeReleaseNULL(fSlots[s].tip);
            OSSafeReleaseNULL(fSlots[s].contactId);
            OSSafeReleaseNULL(fSlots[s].x);
            OSSafeReleaseNULL(fSlots[s].y);
            fSlots[s].parent = NULL;
        }
    }
    fSlotCount = valid;

    if (fSlotCount == 0 || fInputModeElement == NULL) {
        return false;
    }

    fLogMinX = (SInt32)fSlots[0].x->getLogicalMin();
    fLogMaxX = (SInt32)fSlots[0].x->getLogicalMax();
    fLogMinY = (SInt32)fSlots[0].y->getLogicalMin();
    fLogMaxY = (SInt32)fSlots[0].y->getLogicalMax();
    fPhysWidth = physicalSize01mm(fSlots[0].x, kDefaultPhysWidth);
    fPhysHeight = physicalSize01mm(fSlots[0].y, kDefaultPhysHeight);
    return fLogMaxX > fLogMinX && fLogMaxY > fLogMinY;
}

void
PDPrecisionTouchpad::enablePrecisionMode(void)
{
    if (fInputModeElement != NULL) {
        fInputModeElement->setValue(kPTPInputModeTouchpad);
    }
    if (fSurfaceSwitchElement != NULL) {
        fSurfaceSwitchElement->setValue(1);
    }
    if (fButtonSwitchElement != NULL) {
        fButtonSwitchElement->setValue(1);
    }
}

bool
PDPrecisionTouchpad::start(IOService *provider)
{
    if (!super::start(provider)) {
        return false;
    }
    fInterface = OSDynamicCast(IOHIDInterface, provider);
    if (fInterface == NULL) {
        super::stop(provider);
        return false;
    }
    fInterface->retain();
    if (!parseElements()) {
        OSSafeReleaseNULL(fInterface);
        super::stop(provider);
        return false;
    }

    clock_interval_to_absolutetime_interval(kTapMaxDurationMs, kMillisecondScale, &fTapTimeoutAbs);
    clock_interval_to_absolutetime_interval(kHybridTimeoutMs, kMillisecondScale, &fHybridTimeoutAbs);

    if (!fInterface->open(this, 0, &PDPrecisionTouchpad::handleReportAction, NULL)) {
        IOLog("PDPrecisionTouchpad: failed to open IOHIDInterface\n");
        OSSafeReleaseNULL(fInterface);
        super::stop(provider);
        return false;
    }
    fOpened = true;

    enablePrecisionMode();

    fMouseIndex = PDHIDAllocateMouseIndex();
    PDHIDPublishMouseDevice();
    fMousePublished = true;

    IOLog("PDPrecisionTouchpad: %u slots, report %u, %dx%d (%d.%02d x %d.%02d mm)\n",
          fSlotCount, fTouchpadReportID,
          fLogMaxX - fLogMinX, fLogMaxY - fLogMinY,
          fPhysWidth / 100, fPhysWidth % 100,
          fPhysHeight / 100, fPhysHeight % 100);
    return true;
}

bool
PDPrecisionTouchpad::didTerminate(IOService *provider, IOOptionBits options, bool *defer)
{
    // Closing a terminated provider is what schedules stop() on this driver.
    IOHIDInterface *iface = fInterface;
    fInterface = NULL;
    if (fOpened && iface != NULL) {
        fOpened = false;
        iface->close(this);
    }
    OSSafeReleaseNULL(iface);
    return super::didTerminate(provider, options, defer);
}

void
PDPrecisionTouchpad::stop(IOService *provider)
{
    IOHIDInterface *iface = fInterface;
    fInterface = NULL;
    if (fOpened && iface != NULL) {
        fOpened = false;
        iface->close(this);
    }
    if (fMousePublished) {
        if (fButtons != 0) {
            PDHIDPushMouseEvent(fMouseIndex, 0, 0, 0, 0);
            fButtons = 0;
        }
        PDHIDUnpublishMouseDevice();
        fMousePublished = false;
    }
    OSSafeReleaseNULL(iface);
    super::stop(provider);
}

void
PDPrecisionTouchpad::free(void)
{
    OSSafeReleaseNULL(fInterface);
    OSSafeReleaseNULL(fInputModeElement);
    OSSafeReleaseNULL(fSurfaceSwitchElement);
    OSSafeReleaseNULL(fButtonSwitchElement);
    OSSafeReleaseNULL(fContactCountElement);
    OSSafeReleaseNULL(fButtonElement);
    for (UInt32 s = 0; s < kMaxSlots; s++) {
        OSSafeReleaseNULL(fSlots[s].confidence);
        OSSafeReleaseNULL(fSlots[s].tip);
        OSSafeReleaseNULL(fSlots[s].contactId);
        OSSafeReleaseNULL(fSlots[s].x);
        OSSafeReleaseNULL(fSlots[s].y);
        fSlots[s].parent = NULL;
    }
    super::free();
}

SInt32
PDPrecisionTouchpad::scaleAxis(SInt32 value, SInt32 logMin, SInt32 logMax, SInt32 physSize) const
{
    if (value < logMin) {
        value = logMin;
    } else if (value > logMax) {
        value = logMax;
    }
    return (SInt32)((((SInt64)value - (SInt64)logMin) * physSize) / ((SInt64)logMax - (SInt64)logMin));
}

bool
PDPrecisionTouchpad::findPrevContact(UInt32 id, SInt32 *outX, SInt32 *outY) const
{
    for (UInt32 i = 0; i < fPrevFingers; i++) {
        if (fPrevContacts[i].id == id) {
            *outX = fPrevContacts[i].x;
            *outY = fPrevContacts[i].y;
            return true;
        }
    }
    return false;
}

void
PDPrecisionTouchpad::pushMotion(UInt8 buttons, SInt32 dx, SInt32 dy, SInt32 wheel)
{
    do {
        SInt8 sx = (SInt8)(dx > 127 ? 127 : dx < -127 ? -127 : dx);
        SInt8 sy = (SInt8)(dy > 127 ? 127 : dy < -127 ? -127 : dy);
        SInt8 sw = (SInt8)(wheel > 127 ? 127 : wheel < -127 ? -127 : wheel);

        PDHIDPushMouseEvent(fMouseIndex, buttons, sx, sy, sw);
        dx -= sx;
        dy -= sy;
        wheel -= sw;
    } while (dx != 0 || dy != 0 || wheel != 0);
}

void
PDPrecisionTouchpad::handleReportAction(OSObject *target, AbsoluteTime timestamp, IOMemoryDescriptor *,
                                        IOHIDReportType type, UInt32 reportID, void *)
{
    PDPrecisionTouchpad *self = OSDynamicCast(PDPrecisionTouchpad, target);

    if (self != NULL && type == kIOHIDReportTypeInput) {
        self->handleReport(AbsoluteTime_to_scalar(&timestamp), reportID);
    }
}

void
PDPrecisionTouchpad::handleReport(uint64_t timestamp, UInt32 reportID)
{
    if (fTouchpadReportID != 0 && reportID != fTouchpadReportID) {
        return;
    }
    if (timestamp == 0) {
        timestamp = mach_absolute_time();
    }

    UInt32 contactCount = fContactCountElement != NULL ? fContactCountElement->getValue() : fSlotCount;
    bool button = fButtonElement != NULL && fButtonElement->getValue() != 0;

    // first packet of a frame carries Contact Count > 0 (or 0 when all fingers lifted);
    // hybrid-mode continuation packets carry Contact Count == 0 immediately afterwards
    bool isContinuation = (contactCount == 0 && fFrameExpected > fFrameSeenSlots &&
                           timestamp >= fFrameStartTime &&
                           (timestamp - fFrameStartTime) <= fHybridTimeoutAbs);
    if (!isContinuation) {
        fFrameReceived = 0;
        fFrameSeenSlots = 0;
        fFrameExpected = contactCount > kMaxContacts ? kMaxContacts : contactCount;
        fFrameButton = button;
        fFrameStartTime = timestamp;
    }

    UInt32 slotsThisPacket = fSlotCount;
    if (fContactCountElement != NULL) {
        UInt32 remaining = fFrameExpected > fFrameSeenSlots ? fFrameExpected - fFrameSeenSlots : 0;
        if (slotsThisPacket > remaining) {
            slotsThisPacket = remaining;
        }
    }

    for (UInt32 s = 0; s < slotsThisPacket; s++) {
        bool tip = fSlots[s].tip->getValue() != 0;
        bool confident = fSlots[s].confidence == NULL || fSlots[s].confidence->getValue() != 0;

        if (tip && confident && fFrameReceived < kMaxContacts) {
            Contact &c = fFrameContacts[fFrameReceived++];
            c.id = fSlots[s].contactId != NULL ? fSlots[s].contactId->getValue() : s;
            c.x = scaleAxis((SInt32)fSlots[s].x->getValue(), fLogMinX, fLogMaxX, fPhysWidth);
            c.y = scaleAxis((SInt32)fSlots[s].y->getValue(), fLogMinY, fLogMaxY, fPhysHeight);
        }
    }
    fFrameSeenSlots += slotsThisPacket;

    if (fFrameSeenSlots >= fFrameExpected) {
        fFrameExpected = 0;
        fFrameSeenSlots = 0;
        processFrame();
    }
}

void
PDPrecisionTouchpad::processFrame(void)
{
    UInt32 fingers = fFrameReceived;
    UInt32 prevFingers = fPrevFingers;
    bool clicked = fFrameButton;
    SInt32 dx = 0, dy = 0, wheel = 0;

    // Resolve physical clickpad button state before motion so a held click
    // immediately allows click-and-drag with either finger 1 or a second finger.
    // If any finger is in the bottom button area (y > 75%), let the lowest such
    // finger decide left vs right so thumb-press + index-drag gives a left click.
    UInt8 buttons = 0;
    if (clicked) {
        if (fPrevPhysicalButton && fButtons != 0) {
            buttons = fButtons;
        } else {
            const Contact *bottomFinger = NULL;
            for (UInt32 i = 0; i < fingers; i++) {
                if (fFrameContacts[i].y > (fPhysHeight * 75) / 100 &&
                    (bottomFinger == NULL || fFrameContacts[i].y > bottomFinger->y)) {
                    bottomFinger = &fFrameContacts[i];
                }
            }
            if (bottomFinger != NULL) {
                buttons = bottomFinger->x > (fPhysWidth * 65) / 100 ? kRightButton : kLeftButton;
            } else if (fingers >= 3) {
                buttons = kMiddleButton;
            } else if (fingers == 2) {
                buttons = kRightButton;
            } else {
                buttons = kLeftButton;
            }
        }
    }
    fPrevPhysicalButton = clicked;

    if (fingers > 0 && prevFingers == 0) {
        fTouchStartTime = mach_absolute_time();
        fTouchTravel = 0;
        fMostFingers = 0;
        fTouchClicked = false;
        fPostMultiUnlocked = false;
        fPostMultiAnchored = false;
    }
    if (fingers > 0) {
        if (fingers > fMostFingers) {
            fMostFingers = fingers;
        }
        if (clicked) {
            fTouchClicked = true;
        }
    }
    if (fingers != 1) {
        fPostMultiUnlocked = false;
        fPostMultiAnchored = false;
    }

    SInt32 centroidY = 0;
    if (fingers > 0) {
        for (UInt32 i = 0; i < fingers; i++) {
            centroidY += fFrameContacts[i].y;
        }
        centroidY /= (SInt32)fingers;
    }

    // After a 2+ finger touch, hold off on 1-finger pointer motion until the lone
    // finger moves past kPostMultiMoveThreshold (3 mm) so staggered lift-off after
    // a two-finger scroll does not jump the pointer, while deliberate single-finger
    // motion still resumes without lifting.
    bool allowSingleMove = (fingers == 1 && fMostFingers == 1);
    if (fingers == 1 && fMostFingers >= 2 && !clicked) {
        if (!fPostMultiUnlocked) {
            if (!fPostMultiAnchored || fFrameContacts[0].id != fPostMultiContactId) {
                fPostMultiAnchored = true;
                fPostMultiContactId = fFrameContacts[0].id;
                fPostMultiAnchorX = fFrameContacts[0].x;
                fPostMultiAnchorY = fFrameContacts[0].y;
            } else {
                SInt64 adx = (SInt64)fFrameContacts[0].x - (SInt64)fPostMultiAnchorX;
                SInt64 ady = (SInt64)fFrameContacts[0].y - (SInt64)fPostMultiAnchorY;
                SInt64 thresh = kPostMultiMoveThreshold;
                if (adx * adx + ady * ady >= thresh * thresh) {
                    fPostMultiUnlocked = true;
                }
            }
        }
        allowSingleMove = fPostMultiUnlocked;
    }

    if (allowSingleMove || (clicked && buttons != 0 && fingers >= 1)) {
        // Pointer motion: track per Contact ID. When a physical click is held with multiple
        // fingers (e.g., thumb holding the clickpad + index dragging), follow whichever
        // existing contact moved the most so stationary thumb micro-drift is ignored.
        SInt32 bestDx = 0, bestDy = 0, bestMag = -1;
        for (UInt32 i = 0; i < fingers; i++) {
            SInt32 px, py;
            if (!findPrevContact(fFrameContacts[i].id, &px, &py)) {
                continue;
            }
            SInt32 cdx = fFrameContacts[i].x - px;
            SInt32 cdy = fFrameContacts[i].y - py;
            if (absS32(cdx) > kJumpLimit || absS32(cdy) > kJumpLimit) {
                continue;
            }
            SInt32 mag = absS32(cdx) + absS32(cdy);
            if (mag > bestMag) {
                bestMag = mag;
                bestDx = cdx;
                bestDy = cdy;
            }
        }
        if (bestMag >= 0) {
            fTouchTravel += bestMag;
            dx = stepRemainder(&fRemX, bestDx, kPointerDivisor);
            dy = stepRemainder(&fRemY, bestDy, kPointerDivisor);
        } else {
            fRemX = 0;
            fRemY = 0;
        }
        fRemScroll = 0;
    } else if (fingers == 2 && prevFingers == 2 && !clicked) {
        SInt32 rawDy = centroidY - fLastCentroidY;
        if (absS32(rawDy) <= kJumpLimit) {
            fTouchTravel += absS32(rawDy);
            // Positive wheel in PDHIDMouseEvent scrolls up (natural scrolling: fingers down -> wheel > 0)
            wheel = stepRemainder(&fRemScroll, rawDy, kScrollDivisor);
        } else {
            fRemScroll = 0;
        }
        fRemX = 0;
        fRemY = 0;
    } else {
        fRemX = 0;
        fRemY = 0;
        fRemScroll = 0;
    }

    for (UInt32 i = 0; i < fingers; i++) {
        fPrevContacts[i] = fFrameContacts[i];
    }
    fPrevFingers = fingers;
    fLastCentroidY = centroidY;

    if (dx != 0 || dy != 0 || wheel != 0 || buttons != fButtons) {
        pushMotion(buttons, dx, dy, wheel);
        fButtons = buttons;
    }

    // Tap-to-click on release of a brief, stationary touch without physical click
    if (fingers == 0 && prevFingers > 0 && !fTouchClicked && fButtons == 0) {
        uint64_t elapsed = mach_absolute_time() - fTouchStartTime;
        if (elapsed <= fTapTimeoutAbs && fTouchTravel <= kTapMaxTravel) {
            UInt8 tapBtn = fMostFingers >= 3 ? kMiddleButton :
                           fMostFingers == 2 ? kRightButton : kLeftButton;
            PDHIDPushMouseEvent(fMouseIndex, tapBtn, 0, 0, 0);
            PDHIDPushMouseEvent(fMouseIndex, 0, 0, 0, 0);
        }
    }
}
