// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#include "PDTopcaseTrackpad.h"

enum {
    kHeaderLength = 46,
    kFingerLength = 30,
    kMaxFingers = 10,
    kClickOffset = 1,
    kFingerCountOffset = 30,
    kXOffset = 4,
    kYOffset = 6,
    kTouchMajorOffset = 18,
    kTouchMinorOffset = 20,
    kReportID = 0x02,
    kLeftButton = 0x01,
    kRightButton = 0x02,
};

static const SInt32 kPalmSize = 2500;
static const SInt32 kJump = 1500;
static const SInt32 kPointerDivisor = 8;
static const SInt32 kScrollDivisor = 100;
static const UInt32 kTapFrames = 25;
static const SInt32 kTapTravel = 400;

static const UInt8 kDescriptor[] = {
    0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, kReportID, 0x09, 0x01, 0xa1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0xc0, 0xc0,
};

static SInt32
read16(const UInt8 *bytes)
{
    return (SInt16)(bytes[0] | (bytes[1] << 8));
}

static SInt32
step(SInt32 *remainder, SInt32 delta, SInt32 divisor)
{
    SInt32 total = *remainder + delta;
    SInt32 out = total / divisor;

    *remainder = total - out * divisor;
    return out;
}

const UInt8 *
PDTopcaseTrackpad::descriptor(UInt32 *length)
{
    *length = sizeof(kDescriptor);
    return kDescriptor;
}

bool
PDTopcaseTrackpad::isFrame(UInt32 size)
{
    return size >= kHeaderLength && (size - kHeaderLength) % kFingerLength == 0;
}

static void
makeReport(UInt8 *report, UInt8 buttons, SInt32 dx, SInt32 dy, SInt32 wheel)
{
    wheel = wheel > 127 ? 127 : wheel < -127 ? -127 : wheel;
    report[0] = kReportID;
    report[1] = buttons;
    report[2] = (UInt8)(dx & 0xff);
    report[3] = (UInt8)((dx >> 8) & 0xff);
    report[4] = (UInt8)(dy & 0xff);
    report[5] = (UInt8)((dy >> 8) & 0xff);
    report[6] = (UInt8)(SInt8)wheel;
}

UInt32
PDTopcaseTrackpad::convert(const UInt8 *frame, UInt32 size, UInt8 (*reports)[kReportLength])
{
    UInt32 count = frame[kFingerCountOffset];
    UInt32 fingers = 0;
    UInt32 previous = fFingers;
    SInt32 x = 0, y = 0, dx = 0, dy = 0, wheel = 0;
    bool clicked = frame[kClickOffset] != 0;
    UInt32 made = 0;

    if (count > kMaxFingers || kHeaderLength + count * kFingerLength > size) {
        return 0;
    }
    for (UInt32 i = 0; i < count; i++) {
        const UInt8 *finger = frame + kHeaderLength + i * kFingerLength;
        SInt32 major = read16(finger + kTouchMajorOffset);
        SInt32 minor = read16(finger + kTouchMinorOffset);
        if (major <= 0 || minor <= 0 || major >= kPalmSize || minor >= kPalmSize) {
            continue;
        }
        x += read16(finger + kXOffset);
        y += read16(finger + kYOffset);
        fingers++;
    }
    if (fingers > 0) {
        x /= (SInt32)fingers;
        y /= (SInt32)fingers;
    }

    bool jumped = x - fLastX > kJump || fLastX - x > kJump || y - fLastY > kJump || fLastY - y > kJump;
    if (fingers != previous || jumped) {
        fFingers = fingers;
        fRemainderX = 0;
        fRemainderY = 0;
        fRemainderScroll = 0;
    } else if (fingers > 0) {
        fTravel += (x > fLastX ? x - fLastX : fLastX - x) + (y > fLastY ? y - fLastY : fLastY - y);
        if (fingers == 1) {
            dx = step(&fRemainderX, x - fLastX, kPointerDivisor);
            dy = step(&fRemainderY, fLastY - y, kPointerDivisor);
        } else if (fingers == 2) {
            wheel = step(&fRemainderScroll, fLastY - y, kScrollDivisor);
        }
    }
    fLastX = x;
    fLastY = y;

    if (fingers > 0 && previous == 0) {
        fTouchFrames = 0;
        fTravel = 0;
        fMostFingers = 0;
        fTouchClicked = false;
    }
    if (fingers > 0) {
        fTouchFrames++;
        fMostFingers = fingers > fMostFingers ? fingers : fMostFingers;
        fTouchClicked = fTouchClicked || clicked;
    }

    UInt8 buttons = 0;
    if (clicked) {
        buttons = fButtons != 0 ? fButtons : fingers >= 2 ? kRightButton : kLeftButton;
    }
    if (dx != 0 || dy != 0 || wheel != 0 || buttons != fButtons) {
        makeReport(reports[made++], buttons, dx, dy, wheel);
        fButtons = buttons;
    }

    if (fingers == 0 && previous > 0 && !fTouchClicked && fButtons == 0 && fTouchFrames <= kTapFrames &&
        fTravel <= kTapTravel) {
        makeReport(reports[made++], fMostFingers >= 2 ? kRightButton : kLeftButton, 0, 0, 0);
        makeReport(reports[made++], 0, 0, 0, 0);
    }
    return made;
}
