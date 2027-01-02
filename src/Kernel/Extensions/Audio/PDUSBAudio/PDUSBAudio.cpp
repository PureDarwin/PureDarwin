// PDUSBAudio.cpp - USB Audio Class 1.0/2.0 descriptors, clocks, stream routing and feature unit controls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDUSBAudio.h"
#include "PDUSBAudioEngine.h"

#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/audio/IOAudioDefines.h>
#include <IOKit/audio/IOAudioLevelControl.h>
#include <IOKit/audio/IOAudioToggleControl.h>
#include <IOKit/audio/IOAudioTypes.h>

#define super IOAudioDevice
OSDefineMetaClassAndStructors(PDUSBAudio, IOAudioDevice);

// descriptor types and subtypes (Audio 1.0 appendix A / Audio 2.0 appendix A)
enum {
    kDescInterface = 4,
    kDescEndpoint = 5,
    kDescIAD = 0x0B,
    kDescCSInterface = 0x24,
    kDescCSEndpoint = 0x25,
    kACHeader = 1,
    kACInputTerminal = 2,
    kACOutputTerminal = 3,
    kACMixerUnit = 4,
    kACSelectorUnit = 5,
    kACFeatureUnit = 6,
    kACProcessingUnit = 7,
    kACExtensionUnit = 8,
    kACClockSource = 0x0A,
    kACClockSelector = 0x0B,
    kACClockMultiplier = 0x0C,
    kASGeneral = 1,
    kASFormatType = 2,
    kEPGeneral = 1,
    kAudioClass = 1,
    kSubclassControl = 1,
    kSubclassStreaming = 2,
    kProtocolUAC2 = 0x20,
    kFormatPCM = 1,
    kFormatTypeI = 1,
    kTermUSBStreaming = 0x0101,
};

// class requests and control selectors (Audio 1.0 5.2.1 / Audio 2.0 5.2)
enum {
    kSetCur = 0x01,
    kGetCur = 0x81,
    kGetMin = 0x82,
    kGetMax = 0x83,
    kGetRes = 0x84,
    kUAC2Cur = 0x01,
    kUAC2Range = 0x02,
    kMuteControl = 1,
    kVolumeControl = 2,
    kSamplingFreqControl = 1,
    kClockSamFreqControl = 1,
    kClockValidControl = 2,
    kClockSelectorControl = 1,
    kReqInterfaceOut = 0x21,
    kReqInterfaceIn = 0xA1,
    kReqEndpointOut = 0x22,
    kReqEndpointIn = 0xA2,
};

#define kLog(fmt, ...) IOLog("PDUSBAudio: " fmt "\n", ##__VA_ARGS__)

struct PDUSBEntity {
    UInt8 id;
    UInt8 subtype;
    UInt8 sourceCount;
    UInt8 sources[8];
    UInt8 clockId;
    UInt8 clkCtrl;
    UInt16 terminalType;
};

struct PDUSBParserState {
    enum { kMaxEntities = 64, kMaxClocks = 16 };
    UInt16 adc;
    bool owned[256];
    bool foreign[256];
    UInt32 acCount;
    PDUSBEntity entities[kMaxEntities];
    UInt32 entityCount;
    UInt8 clockIds[kMaxClocks];
    UInt32 clockRates[kMaxClocks];
    bool clockOk[kMaxClocks];
    UInt32 clockCount;
};

static UInt16 le16(const UInt8 *p)
{
    return (UInt16)p[0] | ((UInt16)p[1] << 8);
}

static UInt32 rate24(const UInt8 *p)
{
    return (UInt32)p[0] | ((UInt32)p[1] << 8) | ((UInt32)p[2] << 16);
}

static UInt32 le32(const UInt8 *p)
{
    return (UInt32)p[0] | ((UInt32)p[1] << 8) | ((UInt32)p[2] << 16) | ((UInt32)p[3] << 24);
}

static const PDUSBEntity *findEntity(const PDUSBParserState *st, UInt8 id, UInt32 *outIndex = NULL)
{
    for (UInt32 i = 0; i < st->entityCount; i++) {
        if (st->entities[i].id == id) {
            if (outIndex)
                *outIndex = i;
            return &st->entities[i];
        }
    }
    return NULL;
}

static int streamPriority(const PDUSBAudioFormat &f)
{
    UInt16 t = f.terminalType;

    if (!f.input) {
        if (t == 0x0301 || (t >= 0x0304 && t <= 0x0307))
            return 0;
        if (t == 0x0302 || t == 0x0303 || t == 0x0402)
            return 1;
        if (t >= 0x0601 && t <= 0x0604)
            return 2;
        return 3;
    }
    if ((t >= 0x0201 && t <= 0x0205) || t == 0x0401 || t == 0x0402)
        return 0;
    if (t >= 0x0601 && t <= 0x0604)
        return 1;
    return 2;
}

static const char *terminalTypeName(UInt16 t, bool input)
{
    if (!input) {
        if (t == 0x0301 || (t >= 0x0304 && t <= 0x0307))
            return "Speaker";
        if (t == 0x0302 || t == 0x0303)
            return "Headphones";
        if (t == 0x0402)
            return "Headset";
        if (t >= 0x0601 && t <= 0x0604)
            return "Line Output";
        if (t >= 0x0605 && t <= 0x0607)
            return "Digital Output";
        return "USB Audio";
    }
    if (t >= 0x0201 && t <= 0x0205)
        return "Microphone";
    if (t == 0x0402)
        return "Headset Mic";
    if (t >= 0x0601 && t <= 0x0604)
        return "Line Input";
    if (t >= 0x0605 && t <= 0x0607)
        return "Digital Input";
    return "USB Audio Input";
}

// walks backward from a physical Output Terminal until it hits the USB Input Terminal for a stream
static bool traceToUSBInput(const PDUSBParserState *st, UInt8 curId, UInt8 usbInputTermId,
                            UInt8 *outFU, UInt64 &visited, UInt32 depth)
{
    UInt32 idx = 0;
    const PDUSBEntity *e = findEntity(st, curId, &idx);

    if (!e || depth > 16 || idx >= 64 || (visited & (1ULL << idx)))
        return false;
    visited |= 1ULL << idx;
    if (e->subtype == kACInputTerminal)
        return e->id == usbInputTermId;
    for (UInt32 i = 0; i < e->sourceCount; i++) {
        if (traceToUSBInput(st, e->sources[i], usbInputTermId, outFU, visited, depth + 1)) {
            if (e->subtype == kACFeatureUnit && !*outFU)
                *outFU = e->id;
            return true;
        }
    }
    return false;
}

// walks backward from a USB Output Terminal to locate the physical Input Terminal and feature unit
static bool traceToPhysInput(const PDUSBParserState *st, UInt8 curId, UInt16 *physTermType,
                             UInt8 *outFU, UInt8 *physClockId, UInt64 &visited, UInt32 depth)
{
    UInt32 idx = 0;
    const PDUSBEntity *e = findEntity(st, curId, &idx);

    if (!e || depth > 16 || idx >= 64 || (visited & (1ULL << idx)))
        return false;
    visited |= 1ULL << idx;
    if (e->subtype == kACInputTerminal) {
        if (e->terminalType == kTermUSBStreaming)
            return false;
        *physTermType = e->terminalType;
        *physClockId = e->clockId;
        return true;
    }
    for (UInt32 i = 0; i < e->sourceCount; i++) {
        if (traceToPhysInput(st, e->sources[i], physTermType, outFU, physClockId, visited, depth + 1)) {
            if (e->subtype == kACFeatureUnit && !*outFU)
                *outFU = e->id;
            return true;
        }
    }
    return false;
}

bool PDUSBAudio::init(OSDictionary *properties)
{
    if (!super::init(properties))
        return false;
    fControl = NULL;
    fDevice = NULL;
    fRequestLock = IOLockAlloc();
    if (!fRequestLock)
        return false;
    bzero(fStreams, sizeof(fStreams));
    fStreamCount = 0;
    bzero(fFeatureUnits, sizeof(fFeatureUnits));
    fFeatureUnitCount = 0;
    fControlADC = 0;
    fControlDelayMs = 0;
    return true;
}

void PDUSBAudio::free()
{
    if (fRequestLock) {
        IOLockFree(fRequestLock);
        fRequestLock = NULL;
    }
    super::free();
}

IOService *PDUSBAudio::probe(IOService *provider, SInt32 *score)
{
    IOUSBInterface *i = OSDynamicCast(IOUSBInterface, provider);

    if (!i || i->GetInterfaceClass() != kAudioClass || i->GetInterfaceSubClass() != kSubclassControl)
        return NULL;
    kLog("probe: audio control interface %u of %04x:%04x", i->GetInterfaceNumber(),
        i->GetDevice() ? i->GetDevice()->GetVendorID() : 0, i->GetDevice() ? i->GetDevice()->GetProductID() : 0);
    return super::probe(provider, score);
}

// the device's interface nubs are its clients, FindNextInterface has no body in this IOUSBFamily
IOUSBInterface *PDUSBAudio::findInterface(UInt8 number)
{
    OSIterator *it = fDevice->getClientIterator();
    IOUSBInterface *found = NULL;
    OSObject *o;

    while (it && (o = it->getNextObject())) {
        IOUSBInterface *i = OSDynamicCast(IOUSBInterface, o);
        if (i && i->GetInterfaceNumber() == number && i->GetInterfaceClass() == kAudioClass &&
            i->GetInterfaceSubClass() == kSubclassStreaming) {
            found = i;
            break;
        }
    }
    if (it)
        it->release();
    return found;
}

IOUSBPipe *PDUSBAudio::findEndpointPipe(IOUSBInterface *iface, UInt8 endpointAddr, bool in)
{
    IOUSBFindEndpointRequest req;
    IOUSBPipe *p = NULL;

    req.type = kUSBIsoc;
    req.direction = in ? kUSBIn : kUSBOut;
    req.maxPacketSize = 0;
    req.interval = 0;
    while ((p = iface->FindNextPipe(p, &req)) != NULL) {
        const IOUSBEndpointDescriptor *ed = p->GetEndpointDescriptor();
        if (ed && ed->bEndpointAddress == endpointAddr && p->GetMaxPacketSize() != 0)
            return p;
    }
    return NULL;
}

IOReturn PDUSBAudio::classRequest(UInt8 type, UInt8 request, UInt16 value, UInt16 index, void *data, UInt16 length)
{
    IOUSBDevRequest r;
    IOReturn ret = kIOReturnError;

    for (UInt32 attempt = 0; attempt < 2; attempt++) {
        // UAC 2.0 USB audio bridge MCUs (such as Realtek ALC4080) drop back-to-back control requests without pacing
        if (fControlDelayMs)
            IOSleep(attempt ? 5 : fControlDelayMs);
        r.bmRequestType = type;
        r.bRequest = request;
        r.wValue = value;
        r.wIndex = index;
        r.wLength = length;
        r.pData = data;
        r.wLenDone = 0;
        ret = fDevice->DeviceRequest(&r);
        if (ret == kIOReturnSuccess && r.wLenDone != length)
            ret = kIOReturnUnderrun;
        if (ret == kIOReturnSuccess || fControlDelayMs == 0)
            break;
    }
    return ret;
}

const PDUSBFeatureUnit *PDUSBAudio::findFeatureUnit(UInt8 id) const
{
    for (UInt32 i = 0; i < fFeatureUnitCount; i++) {
        if (fFeatureUnits[i].id == id)
            return &fFeatureUnits[i];
    }
    return NULL;
}

PDUSBFeatureUnit *PDUSBAudio::findFeatureUnitMutable(UInt8 id)
{
    for (UInt32 i = 0; i < fFeatureUnitCount; i++) {
        if (fFeatureUnits[i].id == id)
            return &fFeatureUnits[i];
    }
    return NULL;
}

bool PDUSBAudio::featureUnitHasVol(const PDUSBFeatureUnit *fu) const
{
    return fu && (fu->masterVolRW || fu->chanVolMask != 0);
}

bool PDUSBAudio::featureUnitHasMute(const PDUSBFeatureUnit *fu) const
{
    return fu && (fu->masterMuteRW || fu->chanMuteMask != 0);
}

static UInt8 firstEnabledChannel(UInt8 mask)
{
    for (UInt8 ch = 1; ch <= PDUSBAudio::kMaxControlChannels; ch++) {
        if ((mask >> (ch - 1)) & 1)
            return ch;
    }
    return 1;
}

IOReturn PDUSBAudio::setFeatureMute(const PDUSBFeatureUnit *fu, bool muted)
{
    if (!fu)
        return kIOReturnBadArgument;
    UInt16 index = (fu->id << 8) | fControl->GetInterfaceNumber();
    UInt8 req = fControlADC >= 0x200 ? kUAC2Cur : kSetCur;
    UInt8 data = muted ? 1 : 0;

    if (fu->masterMuteRW)
        return classRequest(kReqInterfaceOut, req, (kMuteControl << 8) | 0, index, &data, 1);

    IOReturn ret = kIOReturnSuccess;
    for (UInt8 ch = 1; ch <= fu->numChannels && ch <= kMaxControlChannels; ch++) {
        if ((fu->chanMuteMask >> (ch - 1)) & 1) {
            UInt8 v = data;
            IOReturn r = classRequest(kReqInterfaceOut, req, (kMuteControl << 8) | ch, index, &v, 1);
            if (r != kIOReturnSuccess)
                ret = r;
        }
    }
    return ret;
}

// IOAudioLevelControl exposes one continuous dB interval. Round each write to the
// closest supported level, including when the requested volume falls in a gap.
static SInt16 nearestVolume(const PDUSBFeatureUnit *fu, SInt16 volume)
{
    SInt32 best = 0, distance = 65536;
    for (UInt16 i = 0; i < fu->rangeCount; i++) {
        const PDUSBVolumeRange &r = fu->ranges[i];
        SInt32 v = volume < r.lo ? r.lo : (volume > r.hi ? r.hi : volume);
        v = r.lo + ((v - r.lo + r.step / 2) / r.step) * r.step;
        SInt32 delta = v > volume ? v - volume : volume - v;
        if (delta < distance || (delta == distance && v < best)) {
            best = v;
            distance = delta;
        }
    }
    return (SInt16)best;
}

IOReturn PDUSBAudio::setFeatureVolume(const PDUSBFeatureUnit *fu, SInt16 volume)
{
    if (!fu)
        return kIOReturnBadArgument;
    UInt16 index = (fu->id << 8) | fControl->GetInterfaceNumber();
    UInt8 req = fControlADC >= 0x200 ? kUAC2Cur : kSetCur;
    if (!fu->rangeCount)
        return kIOReturnNotReady;
    volume = nearestVolume(fu, volume);
    UInt8 data[2] = { (UInt8)volume, (UInt8)((UInt16)volume >> 8) };

    if (fu->masterVolRW)
        return classRequest(kReqInterfaceOut, req, (kVolumeControl << 8) | 0, index, data, 2);

    IOReturn ret = kIOReturnSuccess;
    for (UInt8 ch = 1; ch <= fu->numChannels && ch <= kMaxControlChannels; ch++) {
        if ((fu->chanVolMask >> (ch - 1)) & 1) {
            UInt8 v[2] = { data[0], data[1] };
            IOReturn r = classRequest(kReqInterfaceOut, req, (kVolumeControl << 8) | ch, index, v, 2);
            if (r != kIOReturnSuccess)
                ret = r;
        }
    }
    return ret;
}

bool PDUSBAudio::getFeatureVolumeRange(PDUSBFeatureUnit *fu, SInt16 *lo, SInt16 *hi, SInt16 *cur)
{
    if (!featureUnitHasVol(fu))
        return false;
    UInt8 cn = fu->masterVolRW ? 0 : firstEnabledChannel(fu->chanVolMask);
    UInt16 index = (fu->id << 8) | fControl->GetInterfaceNumber();
    UInt16 val = (kVolumeControl << 8) | cn;
    bool uac2 = fControlADC >= 0x200;
    UInt8 buf[2 + PDUSBFeatureUnit::kMaxVolumeRanges * 6];
    UInt16 count = 1;

    fu->rangeCount = 0;
    if (uac2) {
        if (classRequest(kReqInterfaceIn, kUAC2Range, val, index, buf, 2) != kIOReturnSuccess)
            return false;
        count = le16(buf);
        if (!count || count > PDUSBFeatureUnit::kMaxVolumeRanges ||
            classRequest(kReqInterfaceIn, kUAC2Range, val, index, buf, 2 + count * 6) != kIOReturnSuccess ||
            le16(buf) != count)
            return false;
    } else {
        if (classRequest(kReqInterfaceIn, kGetMin, val, index, buf + 2, 2) != kIOReturnSuccess ||
            classRequest(kReqInterfaceIn, kGetMax, val, index, buf + 4, 2) != kIOReturnSuccess)
            return false;
        if (classRequest(kReqInterfaceIn, kGetRes, val, index, buf + 6, 2) != kIOReturnSuccess)
            buf[6] = buf[7] = 0;
    }

    for (UInt16 i = 0; i < count; i++) {
        const UInt8 *sub = buf + 2 + 6 * i;
        SInt32 minV = (SInt16)le16(sub), maxV = (SInt16)le16(sub + 2);
        UInt16 step = le16(sub + 4);
        if (!step)
            step = 1;
        if (minV == -32768) // silence sentinel
            minV += step;
        if (maxV < minV)
            continue;
        maxV -= (maxV - minV) % step;
        if (!fu->rangeCount || minV < *lo)
            *lo = minV;
        if (!fu->rangeCount || maxV > *hi)
            *hi = maxV;
        PDUSBVolumeRange &r = fu->ranges[fu->rangeCount++];
        r.lo = minV;
        r.hi = maxV;
        r.step = step;
    }
    if (!fu->rangeCount)
        return false;
    if (cur) {
        *cur = classRequest(kReqInterfaceIn, uac2 ? kUAC2Cur : kGetCur, val, index, buf, 2) == kIOReturnSuccess
            ? (SInt16)le16(buf) : *hi;
    }
    return true;
}

UInt8 PDUSBAudio::resolveClockEntity(const PDUSBParserState *parser, UInt8 id)
{
    UInt8 acIf = fControl->GetInterfaceNumber();

    for (int hop = 0; hop < 8 && id; hop++) {
        const PDUSBEntity *e = findEntity(parser, id);
        if (!e)
            return 0;
        if (e->subtype == kACClockSource)
            return e->id;
        if (e->subtype == kACClockMultiplier) {
            id = e->sourceCount ? e->sources[0] : 0;
            continue;
        }
        if (e->subtype == kACClockSelector) {
            UInt8 pin = 0;
            UInt16 index = (e->id << 8) | acIf;
            IOReturn r = classRequest(kReqInterfaceIn, kUAC2Cur, kClockSelectorControl << 8, index, &pin, 1);
            if (r != kIOReturnSuccess || pin == 0 || pin > e->sourceCount) {
                if (!e->sourceCount || (e->sourceCount > 1 && (e->clkCtrl & 3) != 3))
                    return 0;
                pin = 1;
                if ((e->clkCtrl & 3) == 3 &&
                    classRequest(kReqInterfaceOut, kUAC2Cur, kClockSelectorControl << 8, index, &pin, 1) != kIOReturnSuccess)
                    return 0;
            }
            id = e->sources[pin - 1];
            continue;
        }
        return 0;
    }
    return 0;
}

static void considerClockRate(UInt32 r, UInt32 *best)
{
    static const UInt32 kPreferred[] = { 48000, 44100, 96000, 88200, 192000 };

    if (!r)
        return;
    if (!*best) {
        *best = r;
        return;
    }
    for (UInt32 i = 0; i < sizeof(kPreferred) / sizeof(kPreferred[0]); i++) {
        if (*best == kPreferred[i])
            return;
        if (r == kPreferred[i]) {
            *best = r;
            return;
        }
    }
    if ((r <= 192000 && (*best > 192000 || r > *best)) || (*best > 192000 && r < *best))
        *best = r;
}

bool PDUSBAudio::queryClockRate(UInt8 clockId, bool writable, UInt32 *rate)
{
    UInt16 index = (clockId << 8) | fControl->GetInterfaceNumber();
    UInt16 val = kClockSamFreqControl << 8;
    UInt8 hdr[2] = { 0, 0 };
    UInt32 best = 0;

    if (writable && classRequest(kReqInterfaceIn, kUAC2Range, val, index, hdr, 2) == kIOReturnSuccess) {
        UInt16 count = le16(hdr);
        if (count > 16)
            count = 16;
        if (count >= 1) {
            UInt8 buf[2 + 16 * 12];
            UInt16 len = 2 + count * 12;
            bzero(buf, len);
            if (classRequest(kReqInterfaceIn, kUAC2Range, val, index, buf, len) == kIOReturnSuccess && le16(buf) == le16(hdr)) {
                for (UInt16 i = 0; i < count; i++) {
                    const UInt8 *sub = buf + 2 + i * 12;
                    UInt32 lo = le32(sub), hi = le32(sub + 4), res = le32(sub + 8);
                    static const UInt32 kTry[] = { 48000, 44100, 96000, 88200, 192000 };
                    for (UInt32 t = 0; t < sizeof(kTry) / sizeof(kTry[0]); t++) {
                        UInt32 f = kTry[t];
                        if (f >= lo && f <= hi && (res == 0 || (f - lo) % res == 0))
                            considerClockRate(f, &best);
                    }
                    considerClockRate(lo, &best);
                    considerClockRate(hi, &best);
                }
            }
        }
    }
    if (!best) {
        UInt8 cur[4] = { 0, 0, 0, 0 };
        if (classRequest(kReqInterfaceIn, kUAC2Cur, val, index, cur, 4) == kIOReturnSuccess)
            best = le32(cur);
    }
    *rate = best;
    return best != 0;
}

// one alternate setting of an AudioStreaming interface, from its interface descriptor up to the next one
bool PDUSBAudio::parseStreamingAlternate(const UInt8 *p, const UInt8 *end, UInt8 interfaceNumber, UInt8 alternate,
                                         const PDUSBParserState *parser, PDUSBAudioFormat *out, UInt8 *terminalLink)
{
    if (end - p < 9 || p[0] < 9 || p[0] > end - p || p[1] != kDescInterface)
        return false;
    PDUSBAudioFormat f;
    bool uac2 = p[7] == kProtocolUAC2 || parser->adc >= 0x200;
    bool pcm = false, typeI = false, haveEndpoint = false;
    UInt32 best = 0;
    UInt8 term = 0;

    bzero(&f, sizeof(f));
    f.interfaceNumber = interfaceNumber;
    f.alternate = alternate;
    f.uac2 = uac2;
    for (p += p[0]; p < end; p += p[0]) {
        if (end - p < 2 || p[0] < 2 || p[0] > end - p)
            return false;
        if (p[1] == kDescInterface || p[1] == kDescIAD)
            break;
        if ((p[1] == kDescCSInterface || p[1] == kDescCSEndpoint) && p[0] < 3)
            return false;
        if (p[1] == kDescCSInterface && p[2] == kASGeneral) {
            if (uac2 && p[0] >= 16) {
                term = p[3];
                pcm = p[5] == kFormatTypeI && (le32(p + 6) & 1) != 0;
                f.channels = p[10];
            } else if (!uac2 && p[0] >= 7) {
                term = p[3];
                pcm = le16(p + 5) == kFormatPCM;
            }
        } else if (p[1] == kDescCSInterface && p[2] == kASFormatType) {
            if (uac2 && p[0] >= 6 && p[3] == kFormatTypeI) {
                typeI = true;
                f.subframeBytes = p[4];
                f.bits = p[5];
            } else if (!uac2 && p[0] >= 8 && p[3] == kFormatTypeI) {
                typeI = true;
                f.channels = p[4];
                f.subframeBytes = p[5];
                f.bits = p[6];
                UInt8 n = p[7];
                if (p[0] < 8 + 3 * (n ? n : 2))
                    return false;
                if (n == 0) {
                    UInt32 lo = rate24(p + 8), hi = rate24(p + 11);
                    best = (lo <= 48000 && hi >= 48000) ? 48000 : (lo <= 44100 && hi >= 44100) ? 44100 : hi;
                }
                for (UInt8 k = 0; k < n; k++)
                    considerClockRate(rate24(p + 8 + 3 * k), &best);
            }
        } else if (p[1] == kDescEndpoint && p[0] >= 7) {
            UInt8 addr = p[2], attr = p[3];
            UInt16 raw = le16(p + 4);
            UInt16 size = (raw & 0x7ff) * (1 + ((raw >> 11) & 3));
            bool in = (addr & 0x80) != 0;

            if ((attr & 3) != 1)
                continue;
            // an IN beside an OUT data endpoint, or one marked usage 1 (usb 2.0 9.6.6), is the feedback
            if (in && (((attr >> 4) & 3) == 1 || (haveEndpoint && !f.input))) {
                f.feedbackEndpoint = addr;
                continue;
            }
            if (haveEndpoint && !(f.input && !in))
                continue;
            if (haveEndpoint && f.input && !in)
                f.feedbackEndpoint = f.endpoint;
            f.endpoint = addr;
            f.input = in;
            f.maxPacket = size;
            f.syncType = (attr >> 2) & 3;
            f.interval = p[6];
            if (!in && !uac2 && p[0] >= 9 && p[8])
                f.feedbackEndpoint = p[8] | 0x80;
            haveEndpoint = true;
        } else if (!uac2 && p[1] == kDescCSEndpoint && p[0] >= 4 && p[2] == kEPGeneral) {
            f.rateControl = (p[3] & 1) != 0;
        }
    }
    if (!pcm || !typeI || !haveEndpoint || !f.channels || !f.maxPacket || (!uac2 && !best))
        return false;
    if (f.subframeBytes < 2 || f.subframeBytes > 4 || f.bits < 16 || f.bits > f.subframeBytes * 8)
        return false;
    f.rate = best;
    *out = f;
    *terminalLink = term;
    return true;
}

// two passes: first collect AudioControl header, IAD ownership and entity graph, then select streaming alternates
bool PDUSBAudio::parseDescriptors()
{
    const IOUSBConfigurationDescriptor *cfg = fDevice->GetFullConfigurationDescriptor(0);
    UInt8 controlNumber = fControl->GetInterfaceNumber();
    UInt8 curNumber = 0xff, curClass = 0, curSub = 0;

    // a controller that stalled once: ask again before giving up
    for (int i = 0; !cfg && i < 3; i++) {
        IOSleep(200);
        cfg = fDevice->GetFullConfigurationDescriptor(0);
    }
    if (!cfg)
        return false;
    PDUSBParserState *parser = (PDUSBParserState *)IOMalloc(sizeof(PDUSBParserState));
    if (!parser)
        return false;
    bzero(parser, sizeof(*parser));

    const UInt8 *base = (const UInt8 *)cfg, *end = base + cfg->wTotalLength;
    for (const UInt8 *p = base; end - p >= 2 && p[0] >= 2 && p[0] <= end - p; p += p[0]) {
        if (p[1] == kDescIAD && p[0] >= 8) {
            UInt32 first = p[2], limit = first + p[3];
            bool ours = controlNumber >= first && controlNumber < limit;
            for (UInt32 k = first; k < limit && k < 256; k++) {
                if (ours)
                    parser->owned[k] = true;
                else
                    parser->foreign[k] = true;
            }
        } else if (p[1] == kDescInterface && p[0] >= 9) {
            curNumber = p[2];
            curClass = p[5];
            curSub = p[6];
            if (curClass == kAudioClass && curSub == kSubclassControl && p[3] == 0)
                parser->acCount++;
        } else if (p[1] == kDescCSInterface && curNumber == controlNumber && curClass == kAudioClass && p[0] >= 4) {
            UInt8 sub = p[2];
            if (sub == kACHeader && p[0] >= 5) {
                parser->adc = le16(p + 3);
                fControlADC = parser->adc;
                if (fControlADC >= 0x200)
                    fControlDelayMs = 2;
                if (parser->adc < 0x200 && p[0] >= 8) {
                    for (UInt32 k = 0; k < p[7] && 8 + k < p[0]; k++)
                        parser->owned[p[8 + k]] = true;
                }
                continue;
            }
            if (parser->entityCount >= PDUSBParserState::kMaxEntities)
                continue;
            PDUSBEntity &e = parser->entities[parser->entityCount];
            bzero(&e, sizeof(e));
            e.id = p[3];
            e.subtype = sub;
            bool uac2 = parser->adc >= 0x200;

            if (sub == kACInputTerminal && (uac2 ? p[0] >= 17 : p[0] >= 12)) {
                e.terminalType = le16(p + 4);
                e.clockId = uac2 ? p[7] : 0;
                parser->entityCount++;
            } else if (sub == kACOutputTerminal && (uac2 ? p[0] >= 12 : p[0] >= 9)) {
                e.terminalType = le16(p + 4);
                e.sources[0] = p[7];
                e.sourceCount = 1;
                e.clockId = uac2 ? p[8] : 0;
                parser->entityCount++;
            } else if ((sub == kACMixerUnit || sub == kACSelectorUnit) && p[0] >= 6) {
                UInt8 n = p[4];
                for (UInt8 k = 0; k < n && k < 8 && 5 + k < p[0]; k++)
                    e.sources[e.sourceCount++] = p[5 + k];
                parser->entityCount++;
            } else if ((sub == kACProcessingUnit || sub == kACExtensionUnit) && p[0] >= 8) {
                UInt8 n = p[6];
                for (UInt8 k = 0; k < n && k < 8 && 7 + k < p[0]; k++)
                    e.sources[e.sourceCount++] = p[7 + k];
                parser->entityCount++;
            } else if (sub == kACFeatureUnit && p[0] >= 7) {
                e.sources[0] = p[4];
                e.sourceCount = 1;
                parser->entityCount++;
                if (fFeatureUnitCount < kMaxFeatureUnits) {
                    PDUSBFeatureUnit &fu = fFeatureUnits[fFeatureUnitCount++];
                    bzero(&fu, sizeof(fu));
                    fu.id = p[3];
                    if (uac2 && p[0] >= 9) {
                        UInt32 entries = (p[0] - 5) / 4;
                        UInt32 master = le32(p + 5);
                        fu.masterMuteRW = (master & 0x3) == 3;
                        fu.masterVolRW = ((master >> 2) & 0x3) == 3;
                        fu.numChannels = entries > 1 ? (UInt8)(entries - 1) : 0;
                        for (UInt32 ch = 1; ch < entries && ch <= kMaxControlChannels && 5 + 4 * ch + 4 <= p[0]; ch++) {
                            UInt32 c = le32(p + 5 + 4 * ch);
                            if ((c & 0x3) == 3)
                                fu.chanMuteMask |= (1U << (ch - 1));
                            if (((c >> 2) & 0x3) == 3)
                                fu.chanVolMask |= (1U << (ch - 1));
                        }
                    } else if (!uac2) {
                        UInt8 csz = p[5];
                        if (csz >= 1 && 6 + csz <= p[0]) {
                            UInt8 master = p[6];
                            fu.masterMuteRW = (master & 1) != 0;
                            fu.masterVolRW = (master & 2) != 0;
                            UInt32 entries = (p[0] - 6) / csz;
                            fu.numChannels = entries > 1 ? (UInt8)(entries - 1) : 0;
                            for (UInt32 ch = 1; ch < entries && ch <= kMaxControlChannels && 6 + ch * csz + csz <= p[0]; ch++) {
                                UInt8 c = p[6 + ch * csz];
                                if (c & 1)
                                    fu.chanMuteMask |= (1U << (ch - 1));
                                if (c & 2)
                                    fu.chanVolMask |= (1U << (ch - 1));
                            }
                        }
                    }
                }
            } else if (uac2 && sub == kACClockSource && p[0] >= 8) {
                e.clkCtrl = p[5];
                parser->entityCount++;
            } else if (uac2 && sub == kACClockSelector && p[0] >= 7) {
                UInt8 n = p[4];
                for (UInt8 k = 0; k < n && k < 8 && 5 + k < p[0]; k++)
                    e.sources[e.sourceCount++] = p[5 + k];
                if (5 + n < p[0])
                    e.clkCtrl = p[5 + n];
                parser->entityCount++;
            } else if (uac2 && sub == kACClockMultiplier && p[0] >= 7) {
                e.sources[0] = p[4];
                e.sourceCount = 1;
                e.clkCtrl = p[5];
                parser->entityCount++;
            }
        }
    }

    // Without an IAD, entity IDs identify a function only if there is a single AudioControl interface.
    bool allowUnassociated = !parser->owned[controlNumber] && parser->adc == 0x200 && parser->acCount == 1;

    // pass 2: keep the best streaming alternate per interface and bind its physical terminal, clock and feature unit
    for (const UInt8 *p = base; end - p >= 2 && p[0] >= 2 && p[0] <= end - p; p += p[0]) {
        if (p[1] != kDescInterface || p[0] < 9)
            continue;
        curNumber = p[2];
        if (p[5] != kAudioClass || p[6] != kSubclassStreaming || !p[3] || parser->foreign[curNumber])
            continue;
        if (!parser->owned[curNumber] && !(allowUnassociated && p[7] == kProtocolUAC2))
            continue;

        PDUSBAudioFormat f;
        UInt8 termLink = 0;
        if (!parseStreamingAlternate(p, end, p[2], p[3], parser, &f, &termLink))
            continue;

        if (allowUnassociated) {
            const PDUSBEntity *terminal = findEntity(parser, termLink);
            if (!termLink || !terminal || terminal->terminalType != kTermUSBStreaming ||
                terminal->subtype != (f.input ? kACOutputTerminal : kACInputTerminal))
                continue;
        }

        // resolve topology path, feature unit, physical terminal type, and UAC 2.0 clock rate
        UInt8 rawClock = 0;
        UInt64 visited = 0;
        if (!f.input) {
            const PDUSBEntity *usbIn = findEntity(parser, termLink);
            if (usbIn)
                rawClock = usbIn->clockId;
            for (UInt32 ei = 0; ei < parser->entityCount; ei++) {
                const PDUSBEntity &ot = parser->entities[ei];
                if (ot.subtype != kACOutputTerminal || ot.terminalType == kTermUSBStreaming)
                    continue;
                UInt8 fuId = 0;
                if (traceToUSBInput(parser, ot.id, termLink, &fuId, visited, 0)) {
                    f.terminalType = ot.terminalType;
                    f.featureUnit = fuId;
                    if (!rawClock)
                        rawClock = ot.clockId;
                    break;
                }
            }
        } else {
            const PDUSBEntity *usbOut = findEntity(parser, termLink);
            if (usbOut) {
                UInt8 physClock = 0;
                traceToPhysInput(parser, usbOut->id, &f.terminalType, &f.featureUnit, &physClock, visited, 0);
                rawClock = usbOut->clockId ? usbOut->clockId : physClock;
            }
        }

        if (f.uac2) {
            UInt8 leafClk = resolveClockEntity(parser, rawClock);
            if (!leafClk)
                continue;
            f.clockId = leafClk;
            const PDUSBEntity *cs = findEntity(parser, leafClk);
            if (cs && cs->subtype == kACClockSource) {
                f.rateControl = (cs->clkCtrl & 0x3) == 3;
                f.clockValidControl = ((cs->clkCtrl >> 2) & 0x3) != 0;
            }
            UInt32 rate = 0;
            bool cached = false;
            for (UInt32 c = 0; c < parser->clockCount; c++) {
                if (parser->clockIds[c] == leafClk) {
                    cached = true;
                    rate = parser->clockOk[c] ? parser->clockRates[c] : 0;
                    break;
                }
            }
            if (!cached) {
                bool ok = queryClockRate(leafClk, f.rateControl, &rate);
                if (parser->clockCount < PDUSBParserState::kMaxClocks) {
                    UInt32 ci = parser->clockCount++;
                    parser->clockIds[ci] = leafClk;
                    parser->clockRates[ci] = rate;
                    parser->clockOk[ci] = ok;
                }
            }
            if (!rate)
                continue;
            f.rate = rate;
        }

        int slot = -1;
        for (UInt32 s = 0; s < fStreamCount; s++) {
            if (fStreams[s].format.interfaceNumber == f.interfaceNumber) {
                slot = (int)s;
                break;
            }
        }
        if (slot < 0) {
            if (fStreamCount >= kMaxStreams)
                continue;
            slot = (int)fStreamCount++;
        } else {
            const PDUSBAudioFormat &best = fStreams[slot].format;
            int score = (f.channels == 2 ? 16 : 0) + (f.rate == 48000 ? 8 : 0) +
                        (f.subframeBytes == 2 ? 4 : (f.bits == 24 ? 2 : 0));
            int had = (best.channels == 2 ? 16 : 0) + (best.rate == 48000 ? 8 : 0) +
                      (best.subframeBytes == 2 ? 4 : (best.bits == 24 ? 2 : 0));
            if (score <= had)
                continue;
        }
        fStreams[slot].format = f;
    }

    // UAC 1.0 compatibility fallback when graph tracing did not encounter a feature unit directly
    if (fControlADC < 0x200 && fFeatureUnitCount > 0) {
        for (UInt32 s = 0; s < fStreamCount; s++) {
            if (!fStreams[s].format.input && !fStreams[s].format.featureUnit) {
                for (UInt32 k = 0; k < fFeatureUnitCount; k++) {
                    if (featureUnitHasVol(&fFeatureUnits[k]) || featureUnitHasMute(&fFeatureUnits[k])) {
                        fStreams[s].format.featureUnit = fFeatureUnits[k].id;
                        break;
                    }
                }
                break;
            }
        }
    }

    IOFree(parser, sizeof(PDUSBParserState));
    if (fStreamCount == 0) {
        kLog("no supported PCM audio stream (UAC %x.%02x)", fControlADC >> 8, fControlADC & 0xff);
        return false;
    }

    // place outputs before inputs and analog speakers/mics ahead of headphones and S/PDIF so coreaudiod picks line out first
    for (UInt32 i = 1; i < fStreamCount; i++) {
        PDUSBAudioStream cur = fStreams[i];
        int curKey = (cur.format.input ? 16 : 0) + streamPriority(cur.format);
        UInt32 j = i;
        while (j > 0) {
            const PDUSBAudioFormat &prev = fStreams[j - 1].format;
            int prevKey = (prev.input ? 16 : 0) + streamPriority(prev);
            if (prevKey < curKey || (prevKey == curKey && prev.interfaceNumber <= cur.format.interfaceNumber))
                break;
            fStreams[j] = fStreams[j - 1];
            j--;
        }
        fStreams[j] = cur;
    }

    return true;
}

// Avoid reprogramming a clock shared with another running stream.
IOReturn PDUSBAudio::setSampleRate(const PDUSBAudioFormat &f)
{
    UInt8 data[4] = { (UInt8)f.rate, (UInt8)(f.rate >> 8), (UInt8)(f.rate >> 16), (UInt8)(f.rate >> 24) };
    UInt8 back[4];
    IOReturn r;
    if (!f.uac2) {
        if (!f.rateControl)
            return kIOReturnSuccess;
        r = classRequest(kReqEndpointOut, kSetCur, kSamplingFreqControl << 8, f.endpoint, data, 3);
        if (r != kIOReturnSuccess)
            return r;
        // Some UAC 1.0 devices accept SET_CUR but cannot reliably report the rate.
        r = classRequest(kReqEndpointIn, kGetCur, kSamplingFreqControl << 8, f.endpoint, back, 3);
        if (r != kIOReturnSuccess)
            kLog("ep 0x%02x rate GET_CUR failed: 0x%x", f.endpoint, r);
        else if (rate24(back) != f.rate)
            kLog("ep 0x%02x reports %u Hz after setting %u Hz", f.endpoint, rate24(back), f.rate);
        return kIOReturnSuccess;
    }

    UInt16 index = (f.clockId << 8) | fControl->GetInterfaceNumber();
    UInt16 freq = kClockSamFreqControl << 8;
    r = classRequest(kReqInterfaceIn, kUAC2Cur, freq, index, back, 4);
    if (r != kIOReturnSuccess)
        return r;
    bool verify = le32(back) != f.rate;
    if (verify) {
        if (!f.rateControl)
            return kIOReturnUnsupported;
        r = classRequest(kReqInterfaceOut, kUAC2Cur, freq, index, data, 4);
        if (r != kIOReturnSuccess)
            return r;
    }
    if (f.clockValidControl) {
        for (unsigned tries = 0; ; tries++) {
            UInt8 valid;
            r = classRequest(kReqInterfaceIn, kUAC2Cur, kClockValidControl << 8, index, &valid, 1);
            if (r != kIOReturnSuccess)
                return r;
            if (valid)
                break;
            if (tries == 9)
                return kIOReturnTimeout;
            verify = true;
            IOSleep(5);
        }
    }
    if (verify) {
        r = classRequest(kReqInterfaceIn, kUAC2Cur, freq, index, back, 4);
        if (r != kIOReturnSuccess)
            return r;
        if (le32(back) != f.rate)
            return kIOReturnUnsupported;
    }
    return kIOReturnSuccess;
}

IOReturn PDUSBAudio::selectStream(UInt32 streamIndex, bool on, IOUSBPipe **pipe, IOUSBPipe **feedback)
{
    if (pipe)
        *pipe = NULL;
    if (feedback)
        *feedback = NULL;
    if (streamIndex >= fStreamCount || (on && (!pipe || !feedback)))
        return kIOReturnBadArgument;
    const PDUSBAudioFormat &f = fStreams[streamIndex].format;
    IOUSBInterface *i = fStreams[streamIndex].iface;
    if (!i)
        return kIOReturnNotOpen;

    IOLockLock(fRequestLock);
    IOReturn r = i->SetAlternateInterface(this, 0);
    if (on && r == kIOReturnSuccess) {
        r = i->SetAlternateInterface(this, f.alternate);
        if (r == kIOReturnSuccess)
            r = setSampleRate(f);
        if (r == kIOReturnSuccess) {
            bool needFeedback = !f.input && f.syncType == 1 && f.feedbackEndpoint;
            *pipe = findEndpointPipe(i, f.endpoint, f.input);
            *feedback = needFeedback ? findEndpointPipe(i, f.feedbackEndpoint, true) : NULL;
            if (!*pipe || (needFeedback && !*feedback))
                r = kIOReturnNoDevice;
        }
        if (r != kIOReturnSuccess) {
            *pipe = *feedback = NULL;
            i->SetAlternateInterface(this, 0);
        }
    }
    IOLockUnlock(fRequestLock);
    if (r != kIOReturnSuccess)
        kLog("interface %u alt %u failed: 0x%x", f.interfaceNumber, on ? f.alternate : 0, r);
    return r;
}

// the units without engine controls (such as capture paths) are left unmuted at 0 dB or top step
void PDUSBAudio::openOtherUnits()
{
    IOLockLock(fRequestLock);
    for (UInt32 k = 0; k < fFeatureUnitCount; k++) {
        PDUSBFeatureUnit *fu = &fFeatureUnits[k];
        if (fu->attachedToEngine)
            continue;
        if (featureUnitHasMute(fu) && setFeatureMute(fu, false) != kIOReturnSuccess)
            kLog("unit %u unmute failed", fu->id);
        SInt16 lo, hi;
        if (getFeatureVolumeRange(fu, &lo, &hi, NULL) && setFeatureVolume(fu, 0) != kIOReturnSuccess)
            kLog("unit %u volume failed", fu->id);
    }
    IOLockUnlock(fRequestLock);
}

PDUSBAudioEngine *PDUSBAudio::startEngine(UInt32 streamIndex)
{
    const PDUSBAudioFormat &f = fStreams[streamIndex].format;
    // Probe the active setting and release its bandwidth before publishing the engine.
    IOUSBPipe *pipe = NULL, *feedback = NULL;
    if (selectStream(streamIndex, true, &pipe, &feedback) != kIOReturnSuccess ||
        selectStream(streamIndex, false, NULL, NULL) != kIOReturnSuccess)
        return NULL;

    PDUSBAudioEngine *e = new PDUSBAudioEngine;
    char location[24];
    const char *desc = terminalTypeName(f.terminalType, f.input);

    if (!e || !e->initWithFormat(f, fDevice->GetSpeed() == kUSBDeviceSpeedHigh, streamIndex, desc)) {
        if (e)
            e->release();
        return NULL;
    }
    // vendor, product and streaming interface identify each endpoint stably across boots/replugs
    snprintf(location, sizeof(location), "%04x:%04x:%u", fDevice->GetVendorID(), fDevice->GetProductID(), f.interfaceNumber);
    e->setLocation(location);
    if (activateAudioEngine(e) != kIOReturnSuccess) {
        e->release();
        return NULL;
    }
    kLog("%s: %u Hz, %u ch, %u bit", desc, f.rate, f.channels, f.bits);
    return e;
}

IOReturn PDUSBAudio::volumeChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue)
{
    PDUSBAudio *self = OSDynamicCast(PDUSBAudio, target);
    UInt32 streamIdx = control ? control->getControlID() : kMaxStreams;

    if (!self || !self->fDevice || streamIdx >= self->fStreamCount)
        return kIOReturnBadArgument;
    const PDUSBFeatureUnit *fu = self->findFeatureUnit(self->fStreams[streamIdx].format.featureUnit);
    IOLockLock(self->fRequestLock);
    IOReturn r = self->setFeatureVolume(fu, (SInt16)newValue);
    IOLockUnlock(self->fRequestLock);
    return r;
}

IOReturn PDUSBAudio::muteChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue)
{
    PDUSBAudio *self = OSDynamicCast(PDUSBAudio, target);
    UInt32 streamIdx = control ? control->getControlID() : kMaxStreams;

    if (!self || !self->fDevice || streamIdx >= self->fStreamCount)
        return kIOReturnBadArgument;
    const PDUSBFeatureUnit *fu = self->findFeatureUnit(self->fStreams[streamIdx].format.featureUnit);
    IOLockLock(self->fRequestLock);
    IOReturn r = self->setFeatureMute(fu, newValue != 0);
    IOLockUnlock(self->fRequestLock);
    return r;
}

void PDUSBAudio::addControls(IOAudioEngine *engine, UInt32 streamIndex)
{
    if (streamIndex >= fStreamCount)
        return;
    PDUSBFeatureUnit *fu = findFeatureUnitMutable(fStreams[streamIndex].format.featureUnit);
    if (!fu)
        return;
    fu->attachedToEngine = true;

    if (featureUnitHasMute(fu)) {
        setFeatureMute(fu, false);
        IOAudioToggleControl *mute = IOAudioToggleControl::createMuteControl(false, kIOAudioControlChannelIDAll,
            kIOAudioControlChannelNameAll, streamIndex, kIOAudioControlUsageOutput);
        if (mute) {
            mute->setValueChangeHandler(muteChanged, this);
            engine->addDefaultAudioControl(mute);
            mute->release();
        }
    }
    if (featureUnitHasVol(fu)) {
        SInt16 lo, hi, cur;
        if (getFeatureVolumeRange(fu, &lo, &hi, &cur) && hi > lo) {
            if (cur < lo || cur > hi) {
                cur = nearestVolume(fu, 0);
                setFeatureVolume(fu, cur);
            } else {
                cur = nearestVolume(fu, cur);
            }
            IOAudioLevelControl *volume = IOAudioLevelControl::createVolumeControl(cur, lo, hi, (IOFixed)lo * 256,
                (IOFixed)hi * 256, kIOAudioControlChannelIDAll, kIOAudioControlChannelNameAll, streamIndex,
                kIOAudioControlUsageOutput);
            if (volume) {
                volume->setValueChangeHandler(volumeChanged, this);
                engine->addDefaultAudioControl(volume);
                volume->release();
            }
        }
    }
}

bool PDUSBAudio::initHardware(IOService *provider)
{
    char name[64] = "", maker[64] = "";
    bool anyEngine = false;

    if (!super::initHardware(provider)) {
        kLog("start: the audio family refused");
        return false;
    }
    IOUSBInterface *control = OSDynamicCast(IOUSBInterface, provider);
    if (!control || !control->GetDevice() || !control->open(this)) {
        kLog("start: cannot open the control interface");
        return false;
    }
    fControl = control;
    fDevice = control->GetDevice();
    fControl->retain();
    fDevice->retain();
    if (!parseDescriptors()) {
        kLog("start: the descriptors were not accepted (configuration %s, UAC %x)",
            fDevice->GetFullConfigurationDescriptor(0) ? "read" : "NOT read", fControlADC);
        closeControl();
        return false;
    }

    if (fDevice->GetProductStringIndex())
        fDevice->GetStringDescriptor(fDevice->GetProductStringIndex(), name, sizeof(name));
    if (fDevice->GetManufacturerStringIndex())
        fDevice->GetStringDescriptor(fDevice->GetManufacturerStringIndex(), maker, sizeof(maker));
    const char *devName = name[0] ? name : "USB Audio";
    setDeviceName(devName);
    setDeviceShortName("USB");
    setManufacturerName(maker[0] ? maker : "USB");
    setDeviceTransportType(kIOAudioDeviceTransportTypeUSB);

    for (UInt32 s = 0; s < fStreamCount; s++) {
        PDUSBAudioStream &stream = fStreams[s];
        IOUSBInterface *iface = findInterface(stream.format.interfaceNumber);
        if (!iface || !iface->open(this)) {
            kLog("start: streaming interface %u %s", stream.format.interfaceNumber, iface ? "cannot be opened" : "not found");
            continue;
        }
        iface->retain();
        stream.iface = iface;
        stream.engine = startEngine(s);
        if (!stream.engine) {
            kLog("start: no engine on interface %u", stream.format.interfaceNumber);
            iface->close(this);
            iface->release();
            stream.iface = NULL;
        } else {
            anyEngine = true;
        }
    }
    kLog("start: %u streams, engine %s", (unsigned)fStreamCount, anyEngine ? "running" : "NONE");
    if (!anyEngine) {
        closeControl();
        return false;
    }
    openOtherUnits();
    return true;
}

// an unplug stops the streams before the pipes go, so no transfer completes into freed memory
IOReturn PDUSBAudio::message(UInt32 type, IOService *provider, void *argument)
{
    if (type == kIOMessageServiceIsTerminated || type == kIOMessageServiceIsRequestingClose) {
        for (UInt32 s = 0; s < fStreamCount; s++) {
            if (fStreams[s].engine)
                fStreams[s].engine->shutDown();
        }
    }
    return super::message(type, provider, argument);
}

void PDUSBAudio::stop(IOService *provider)
{
    for (UInt32 s = 0; s < fStreamCount; s++) {
        if (fStreams[s].engine) {
            fStreams[s].engine->shutDown();
            fStreams[s].engine->release();
            fStreams[s].engine = NULL;
        }
        if (fStreams[s].iface) {
            fStreams[s].iface->close(this);
            fStreams[s].iface->release();
            fStreams[s].iface = NULL;
        }
    }
    closeControl();
    super::stop(provider);
}

void PDUSBAudio::closeControl()
{
    if (fControl)
        fControl->close(this);
    OSSafeReleaseNULL(fControl);
    OSSafeReleaseNULL(fDevice);
}
