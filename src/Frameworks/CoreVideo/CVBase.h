#pragma once
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <CoreFoundation/CoreFoundation.h>

#ifdef __cplusplus
#define COREVIDEO_EXPORT extern "C"
#else
#define COREVIDEO_EXPORT extern
#endif

typedef uint64_t CVOptionFlags;

struct CVSMPTETime {
    SInt16 subframes;
    SInt16 subframeDivisor;
    UInt32 counter;
    UInt32 type;
    UInt32 flags;
    SInt16 hours;
    SInt16 minutes;
    SInt16 seconds;
    SInt16 frames;
};

typedef struct CVSMPTETime CVSMPTETime;

typedef struct {
    uint32_t version;
    int32_t videoTimeScale;
    int64_t videoTime;
    uint64_t hostTime;
    double rateScalar;
    int64_t videoRefreshPeriod;
    CVSMPTETime smpteTime;
    uint64_t flags;
    uint64_t reserved;
} CVTimeStamp;

typedef struct {
    int64_t timeValue;
    int32_t timeScale;
    int32_t flags;
} CVTime;

enum { kCVTimeIsIndefinite = 1 << 0 };

enum {
    kCVTimeStampVideoTimeValid = (1ULL << 0),
    kCVTimeStampHostTimeValid = (1ULL << 1),
    kCVTimeStampSMPTETimeValid = (1ULL << 2),
    kCVTimeStampVideoRefreshPeriodValid = (1ULL << 3),
    kCVTimeStampRateScalarValid = (1ULL << 4),
    kCVTimeStampTopField = (1ULL << 16),
    kCVTimeStampBottomField = (1ULL << 17),
    kCVTimeStampVideoHostTimeValid = (kCVTimeStampVideoTimeValid | kCVTimeStampHostTimeValid),
    kCVTimeStampIsInterlaced = (kCVTimeStampTopField | kCVTimeStampBottomField),
};
