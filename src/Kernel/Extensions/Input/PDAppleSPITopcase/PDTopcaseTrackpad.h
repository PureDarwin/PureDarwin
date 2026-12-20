// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#ifndef PD_TOPCASE_TRACKPAD_H
#define PD_TOPCASE_TRACKPAD_H

#include <IOKit/IOTypes.h>

class PDTopcaseTrackpad {
public:
    enum { kReportLength = 7, kMaxReports = 3 };

    static const UInt8 *descriptor(UInt32 *length);
    static bool isFrame(UInt32 size);
    UInt32 convert(const UInt8 *frame, UInt32 size, UInt8 (*reports)[kReportLength]);
    UInt32 fingers(void) const { return fFingers; }

private:
    UInt32 fFingers;
    SInt32 fLastX;
    SInt32 fLastY;
    SInt32 fRemainderX;
    SInt32 fRemainderY;
    SInt32 fRemainderScroll;
    SInt32 fTravel;
    UInt32 fTouchFrames;
    UInt32 fMostFingers;
    bool fTouchClicked;
    UInt8 fButtons;
};

#endif
