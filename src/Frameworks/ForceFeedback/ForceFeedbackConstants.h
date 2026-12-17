// ForceFeedbackConstants.h - macOS ForceFeedback constants and effect structs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef _FORCEFEEDBACK_CONSTANTS_H
#define _FORCEFEEDBACK_CONSTANTS_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>

#ifndef _PD_FF_TYPES
#define _PD_FF_TYPES
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef uint32_t *LPDWORD;
typedef int32_t *LPLONG;
#endif

typedef uint32_t FFEffectParameterFlag;
typedef uint32_t FFEffectStatusFlag;
typedef uint32_t FFProperty;
typedef uint32_t FFCommandFlag;
typedef uint32_t FFEffectStartFlag;
#define FFES_PLAYING 0x00000001UL

#define FF_INFINITE 0xFFFFFFFFUL
#define FF_DEGREES 100
#define FF_NOMINALMAX 10000
#define FFEB_NOTRIGGER 0xFFFFFFFFUL
#define FFJOFS_BUTTON(n) (48 + (n))

#define FFEFF_OBJECTOFFSETS 0x00000002UL
#define FFEFF_CARTESIAN     0x00000010UL
#define FFEFF_POLAR         0x00000020UL
#define FFEFF_SPHERICAL     0x00000040UL

#define FFEP_DURATION              0x00000001UL
#define FFEP_SAMPLEPERIOD          0x00000002UL
#define FFEP_GAIN                  0x00000004UL
#define FFEP_TRIGGERBUTTON         0x00000008UL
#define FFEP_TRIGGERREPEATINTERVAL 0x00000010UL
#define FFEP_AXES                  0x00000020UL
#define FFEP_DIRECTION             0x00000040UL
#define FFEP_ENVELOPE              0x00000080UL
#define FFEP_TYPESPECIFICPARAMS    0x00000100UL
#define FFEP_STARTDELAY            0x00000200UL
#define FFEP_ALLPARAMS             0x000003FFUL

#define FFCAP_ET_CONSTANTFORCE 0x00000001UL
#define FFCAP_ET_RAMPFORCE     0x00000002UL
#define FFCAP_ET_SQUARE        0x00000004UL
#define FFCAP_ET_SINE          0x00000008UL
#define FFCAP_ET_TRIANGLE      0x00000010UL
#define FFCAP_ET_SAWTOOTHUP    0x00000020UL
#define FFCAP_ET_SAWTOOTHDOWN  0x00000040UL
#define FFCAP_ET_SPRING        0x00000080UL
#define FFCAP_ET_DAMPER        0x00000100UL
#define FFCAP_ET_INERTIA       0x00000200UL
#define FFCAP_ET_FRICTION      0x00000400UL
#define FFCAP_ET_CUSTOMFORCE   0x00000800UL

#define FFPROP_FFGAIN     1
#define FFPROP_AUTOCENTER 3

#define FFSFFC_RESET         0x00000001UL
#define FFSFFC_STOPALL       0x00000002UL
#define FFSFFC_PAUSE         0x00000004UL
#define FFSFFC_CONTINUE      0x00000008UL
#define FFSFFC_SETACTUATORSON  0x00000010UL
#define FFSFFC_SETACTUATORSOFF 0x00000020UL

#define FFERR_INVALIDPARAM           ((HRESULT)0x80070057)
#define FFERR_OUTOFMEMORY            ((HRESULT)0x8007000E)
#define FFERR_GENERIC                ((HRESULT)0x80004005)
#define FFERR_DEVICENOTREG           ((HRESULT)0x80040154)
#define FFERR_DEVICEFULL             ((HRESULT)0x80040201)
#define FFERR_MOREDATA               ((HRESULT)0x80040202)
#define FFERR_NOTDOWNLOADED          ((HRESULT)0x80040203)
#define FFERR_HASEFFECTS             ((HRESULT)0x80040204)
#define FFERR_INCOMPLETEEFFECT       ((HRESULT)0x80040206)
#define FFERR_EFFECTPLAYING          ((HRESULT)0x80040208)
#define FFERR_UNPLUGGED              ((HRESULT)0x80040209)
#define FFERR_INVALIDDOWNLOADID      ((HRESULT)0x80040300)
#define FFERR_DEVICEPAUSED           ((HRESULT)0x80040301)
#define FFERR_INTERNAL               ((HRESULT)0x80040302)
#define FFERR_EFFECTTYPEMISMATCH     ((HRESULT)0x80040303)
#define FFERR_UNSUPPORTEDAXIS        ((HRESULT)0x80040304)
#define FFERR_NOTINITIALIZED         ((HRESULT)0x80040305)
#define FFERR_EFFECTTYPENOTSUPPORTED ((HRESULT)0x80040306)
#define FFERR_DEVICERELEASED         ((HRESULT)0x80040307)

#define kFFEffectType_ConstantForce_ID CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x20,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_RampForce_ID     CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x21,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Square_ID        CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x22,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Sine_ID          CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x23,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Triangle_ID      CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x24,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_SawtoothUp_ID    CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x25,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_SawtoothDown_ID  CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x26,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Spring_ID        CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x27,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Damper_ID        CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x28,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Inertia_ID       CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x29,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_Friction_ID      CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x2A,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)
#define kFFEffectType_CustomForce_ID   CFUUIDGetConstantUUIDWithBytes(NULL, 0x13,0x54,0x1C,0x2B,0x8E,0x33,0x11,0xD0,0x9A,0xD0,0x00,0xA0,0xC9,0xA0,0x6E,0x35)

typedef struct FFENVELOPE {
    DWORD dwSize;
    DWORD dwAttackLevel;
    DWORD dwAttackTime;
    DWORD dwFadeLevel;
    DWORD dwFadeTime;
} FFENVELOPE;

typedef struct FFCONSTANTFORCE {
    LONG lMagnitude;
} FFCONSTANTFORCE;

typedef struct FFRAMPFORCE {
    LONG lStart;
    LONG lEnd;
} FFRAMPFORCE;

typedef struct FFPERIODIC {
    DWORD dwMagnitude;
    LONG lOffset;
    DWORD dwPhase;
    DWORD dwPeriod;
} FFPERIODIC;

typedef struct FFCONDITION {
    LONG lOffset;
    LONG lPositiveCoefficient;
    LONG lNegativeCoefficient;
    DWORD dwPositiveSaturation;
    DWORD dwNegativeSaturation;
    LONG lDeadBand;
} FFCONDITION;

typedef struct FFCUSTOMFORCE {
    DWORD cChannels;
    DWORD dwSamplePeriod;
    DWORD cSamples;
    LPLONG rglForceData;
} FFCUSTOMFORCE;

typedef struct FFEFFECT {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwDuration;
    DWORD dwSamplePeriod;
    DWORD dwGain;
    DWORD dwTriggerButton;
    DWORD dwTriggerRepeatInterval;
    DWORD cAxes;
    LPDWORD rgdwAxes;
    LPLONG rglDirection;
    FFENVELOPE *lpEnvelope;
    DWORD cbTypeSpecificParams;
    void *lpvTypeSpecificParams;
    DWORD dwStartDelay;
} FFEFFECT;

typedef struct FFCAPABILITIES {
    uint32_t ffSpecVer;
    uint32_t supportedEffects;
    uint32_t emulatedEffects;
    uint32_t subType;
    uint32_t numFfAxes;
    uint8_t ffAxes[32];
    uint32_t storageCapacity;
    uint32_t playbackCapacity;
    uint32_t driverVer;
    uint32_t firmwareVer;
    uint32_t hardwareVer;
} FFCAPABILITIES;

#endif
