// PDUSBAudio.h - USB Audio Class 1.0/2.0 device: AudioControl entities, clock sources, feature units and streams
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PDUSBAUDIO_H
#define _PDUSBAUDIO_H

#include <IOKit/audio/IOAudioDevice.h>
#include <IOKit/IOLocks.h>
#include <IOKit/usb/IOUSBInterface.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/IOUSBPipe.h>

class PDUSBAudioEngine;
class IOAudioControl;
struct PDUSBParserState;

// one negotiated streaming alternate configuration
struct PDUSBAudioFormat {
    UInt8 interfaceNumber;
    UInt8 alternate;
    UInt8 channels;
    UInt8 subframeBytes;
    UInt8 bits;
    UInt8 endpoint;
    UInt8 syncType;
    UInt8 feedbackEndpoint;
    UInt8 interval;
    UInt8 clockId;
    UInt8 featureUnit;
    UInt16 terminalType;
    bool input;
    bool rateControl;
    bool clockValidControl;
    bool uac2;
    UInt16 maxPacket;
    UInt32 rate;
};

struct PDUSBVolumeRange {
    SInt16 lo, hi;
    UInt16 step;
};

struct PDUSBFeatureUnit {
    enum { kMaxVolumeRanges = 16 };
    PDUSBVolumeRange ranges[kMaxVolumeRanges];
    UInt16 rangeCount;
    UInt8 id;
    UInt8 numChannels;
    bool masterMuteRW;
    bool masterVolRW;
    UInt8 chanMuteMask;
    UInt8 chanVolMask;
    bool attachedToEngine;
};

struct PDUSBAudioStream {
    PDUSBAudioFormat format;
    IOUSBInterface *iface;
    PDUSBAudioEngine *engine;
};

class PDUSBAudio : public IOAudioDevice
{
    OSDeclareDefaultStructors(PDUSBAudio);

public:
    enum { kMaxStreams = 8, kMaxFeatureUnits = 16, kMaxControlChannels = 8 };

    bool init(OSDictionary *properties) override;
    void free() override;
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool initHardware(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn message(UInt32 type, IOService *provider, void *argument = 0) override;
    // the engine asks for these while it starts, before coreaudiod can see it
    void addControls(IOAudioEngine *engine, UInt32 streamIndex);
    // unmutes feature units without engine controls at 0 dB, again at each input start since a
    // wireless headset can reset them when its link comes back
    void openOtherUnits();
    // the stream's alternate for a run, with the pipes it brings, or alt 0 after one
    IOReturn selectStream(UInt32 streamIndex, bool on, IOUSBPipe **pipe, IOUSBPipe **feedback);

private:
    IOUSBInterface *fControl;
    IOUSBDevice *fDevice;
    IOLock *fRequestLock;
    PDUSBAudioStream fStreams[kMaxStreams];
    UInt32 fStreamCount;
    PDUSBFeatureUnit fFeatureUnits[kMaxFeatureUnits];
    UInt32 fFeatureUnitCount;
    UInt16 fControlADC;
    UInt32 fControlDelayMs;

    void closeControl();
    bool parseDescriptors();
    bool parseStreamingAlternate(const UInt8 *p, const UInt8 *end, UInt8 interfaceNumber, UInt8 alternate,
                                 const PDUSBParserState *parser, PDUSBAudioFormat *out, UInt8 *terminalLink);
    IOUSBInterface *findInterface(UInt8 number);
    IOUSBPipe *findEndpointPipe(IOUSBInterface *iface, UInt8 endpointAddr, bool in);
    IOReturn classRequest(UInt8 type, UInt8 request, UInt16 value, UInt16 index, void *data, UInt16 length);
    bool queryClockRate(UInt8 clockId, bool writable, UInt32 *rate);
    UInt8 resolveClockEntity(const PDUSBParserState *parser, UInt8 id);
    const PDUSBFeatureUnit *findFeatureUnit(UInt8 id) const;
    PDUSBFeatureUnit *findFeatureUnitMutable(UInt8 id);
    bool featureUnitHasVol(const PDUSBFeatureUnit *fu) const;
    bool featureUnitHasMute(const PDUSBFeatureUnit *fu) const;
    IOReturn setFeatureMute(const PDUSBFeatureUnit *fu, bool muted);
    IOReturn setFeatureVolume(const PDUSBFeatureUnit *fu, SInt16 volume);
    bool getFeatureVolumeRange(PDUSBFeatureUnit *fu, SInt16 *lo, SInt16 *hi, SInt16 *cur);
    IOReturn setSampleRate(const PDUSBAudioFormat &f);

    PDUSBAudioEngine *startEngine(UInt32 streamIndex);
    static IOReturn volumeChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue);
    static IOReturn muteChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue);
};

#endif
