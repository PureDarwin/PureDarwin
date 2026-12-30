// PDUSBAudioEngine.cpp - one USB audio stream: isochronous transfers drain or fill the sample ring (USB Audio Class 1.0, section 3.7)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDUSBAudioEngine.h"

#include <IOKit/IOCommandGate.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/audio/IOAudioDefines.h>
#include <IOKit/audio/IOAudioStream.h>
#include <IOKit/audio/IOAudioTypes.h>
#include <kern/clock.h>

#define super IOAudioEngine
OSDefineMetaClassAndStructors(PDUSBAudioEngine, IOAudioEngine);

#define kLog(fmt, ...) IOLog("PDUSBAudioEngine: " fmt "\n", ##__VA_ARGS__)

enum {
    kGateStart = 1,
    kGateStop,
    kGateIdleOn,
    kGateIdleOff,
    kGateShutdown,
};

bool PDUSBAudioEngine::initWithFormat(const PDUSBAudioFormat &format, bool highSpeed,
                                      UInt32 streamIndex, const char *description)
{
    if (!super::init(NULL))
        return false;
    fFormat = format;
    fInput = format.input;
    fHighSpeed = highSpeed;
    fStreamIndex = streamIndex;
    strlcpy(fDescription, description && description[0] ? description : (fInput ? "USB Audio Input" : "USB Audio"),
            sizeof(fDescription));
    fPipe = fFeedbackPipe = NULL;
    fStream = NULL;
    fRingMem = NULL;
    fRing = NULL;
    fAudioWorkLoop = NULL;
    fAudioGate = NULL;
    fDone = NULL;
    fBytesPerFrame = format.channels * format.subframeBytes;
    // a high-speed bInterval of n is a packet every 2^(n-1) microframes, full speed sends one a frame
    UInt32 shift = format.interval ? format.interval - 1 : 0;
    fPacketsPerSecond = highSpeed ? (8000 >> (shift > 7 ? 7 : shift)) : 1000;
    if (!fPacketsPerSecond)
        fPacketsPerSecond = 1;
    // target 4 ms per transfer (32 ms queued across 8 transfers) within a 32 KB bounce limit
    UInt32 desired = fPacketsPerSecond >= 8000 ? 32 :
                     fPacketsPerSecond >= 4000 ? 16 :
                     fPacketsPerSecond >= 2000 ? 8 : 4;
    while (desired > 1 && desired * fFormat.maxPacket > 32768)
        desired >>= 1;
    fPacketsPerTransfer = desired;
    fSamplesPerPacket = (UInt32)(((UInt64)format.rate << 16) / fPacketsPerSecond);
    fFraction = 0;
    fHead = 0;
    fInFlight = 0;
    fRunning = fIdleStream = fGone = false;
    fLoggedErrors = 0;
    fLastService = 0;
    fMaxGapUs = 0;
    fMinQueued = kTransfers;
    bzero(fTransfers, sizeof(fTransfers));
    bzero(&fFeedback, sizeof(fFeedback));
    return true;
}

bool PDUSBAudioEngine::initHardware(IOService *provider)
{
    IOAudioStreamFormat format;
    IOAudioSampleRate rate;

    if (!super::initHardware(provider))
        return false;
    setDescription(fDescription);

    fAudioWorkLoop = IOWorkLoop::workLoop();
    fAudioGate = IOCommandGate::commandGate(this);
    fDone = IOInterruptEventSource::interruptEventSource(this, &PDUSBAudioEngine::completionsReady);
    if (!fAudioWorkLoop || !fAudioGate || !fDone)
        return false;
    if (fAudioWorkLoop->addEventSource(fAudioGate) != kIOReturnSuccess ||
        fAudioWorkLoop->addEventSource(fDone) != kIOReturnSuccess)
        return false;

    fRingMem = IOBufferMemoryDescriptor::withCapacity(kRingFrames * fBytesPerFrame, kIODirectionInOut);
    if (!fRingMem)
        return false;
    fRing = (UInt8 *)fRingMem->getBytesNoCopy();
    bzero(fRing, kRingFrames * fBytesPerFrame);

    for (int i = 0; i < kTransfers; i++) {
        fTransfers[i].buffer = IOBufferMemoryDescriptor::withCapacity(fFormat.maxPacket * fPacketsPerTransfer, kIODirectionInOut);
        if (!fTransfers[i].buffer)
            return false;
    }
    if (!fInput && fFormat.syncType == 1 && fFormat.feedbackEndpoint) {
        fFeedback.buffer = IOBufferMemoryDescriptor::withCapacity(4, kIODirectionIn);
        if (!fFeedback.buffer)
            return false;
    }

    fStream = new IOAudioStream;
    if (!fStream || !fStream->initWithAudioEngine(this, fInput ? kIOAudioStreamDirectionInput : kIOAudioStreamDirectionOutput, 1))
        return false;
    bzero(&format, sizeof(format));
    format.fNumChannels = fFormat.channels;
    format.fSampleFormat = kIOAudioStreamSampleFormatLinearPCM;
    format.fNumericRepresentation = kIOAudioStreamNumericRepresentationSignedInt;
    format.fBitDepth = fFormat.bits;
    format.fBitWidth = fFormat.subframeBytes * 8;
    format.fAlignment = (fFormat.bits < fFormat.subframeBytes * 8) ? kIOAudioStreamAlignmentHighByte : kIOAudioStreamAlignmentLowByte;
    format.fByteOrder = kIOAudioStreamByteOrderLittleEndian;
    format.fIsMixable = true;
    rate.whole = fFormat.rate;
    rate.fraction = 0;
    fStream->addAvailableFormat(&format, &rate, &rate);
    fStream->setSampleBuffer(fRing, kRingFrames * fBytesPerFrame);
    fStream->setFormat(&format);
    if (addAudioStream(fStream) != kIOReturnSuccess)
        return false;
    setSampleRate(&rate);
    setNumSampleFramesPerBuffer(kRingFrames);
    useHiResSampleInterval();
    numErasesPerBuffer = 32;

    // output runs a queue of transfers ahead of what plays, input lands a transfer behind what was captured,
    // clients stay a transfer beyond either
    UInt32 oneTransfer = (UInt32)(((UInt64)fPacketsPerTransfer * fFormat.rate + fPacketsPerSecond - 1) / fPacketsPerSecond);
    UInt32 queued = (UInt32)(((UInt64)kTransfers * fPacketsPerTransfer * fFormat.rate + fPacketsPerSecond - 1) / fPacketsPerSecond);
    if (fInput) {
        setInputSampleLatency(oneTransfer);
        setSampleOffset(2 * oneTransfer);
    } else {
        setOutputSampleLatency(queued);
        setSampleOffset(queued + oneTransfer);
    }

    PDUSBAudio *device = OSDynamicCast(PDUSBAudio, provider);
    if (device && !fInput)
        device->addControls(this, fStreamIndex);
    return true;
}

// the head moves over the ring, a pass over its end is a loop for the family, dated back by the frames past it
void PDUSBAudioEngine::advanceHead(UInt32 frames)
{
    UInt32 head = fHead + frames;

    if (head >= kRingFrames) {
        AbsoluteTime now = fClock, past;

        head -= kRingFrames;
        nanoseconds_to_absolutetime((UInt64)head * 1000000000ULL / fFormat.rate, &past);
        now -= past;
        takeTimeStamp(true, &now);
    }
    fHead = head;
}

// output: the next packets from the ring at the head, sized by the nominal or fed-back rate.
// input: room for a full packet each, the device sends what it has
void PDUSBAudioEngine::fillTransfer(Transfer *t)
{
    UInt8 *out = (UInt8 *)t->buffer->getBytesNoCopy();
    UInt32 total = 0;

    for (UInt32 k = 0; k < fPacketsPerTransfer; k++) {
        if (fInput) {
            t->frames[k].frReqCount = fFormat.maxPacket;
            continue;
        }
        UInt32 acc = fFraction + fSamplesPerPacket;
        UInt32 samples = acc >> 16;

        fFraction = acc & 0xffff;
        if (samples * fBytesPerFrame > fFormat.maxPacket)
            samples = fFormat.maxPacket / fBytesPerFrame;
        // Idle packets follow the same fractional rate without advancing the sample ring.
        if (!fRunning)
            bzero(out + total, samples * fBytesPerFrame);
        for (UInt32 done = 0; fRunning && done < samples;) {
            UInt32 run = kRingFrames - fHead;
            if (run > samples - done)
                run = samples - done;
            memcpy(out + total + done * fBytesPerFrame, fRing + fHead * fBytesPerFrame, run * fBytesPerFrame);
            done += run;
            advanceHead(run);
        }
        t->frames[k].frReqCount = samples * fBytesPerFrame;
        total += samples * fBytesPerFrame;
    }
}

// input: what each packet brought, appended to the ring at the head
void PDUSBAudioEngine::drainTransfer(Transfer *t)
{
    const UInt8 *in = (const UInt8 *)t->buffer->getBytesNoCopy();
    UInt32 offset = 0;

    for (UInt32 k = 0; k < fPacketsPerTransfer; k++) {
        UInt32 got = t->frames[k].frStatus == kIOReturnSuccess ? t->frames[k].frActCount / fBytesPerFrame : 0;
        for (UInt32 done = 0; done < got;) {
            UInt32 run = kRingFrames - fHead;
            if (run > got - done)
                run = got - done;
            memcpy(fRing + fHead * fBytesPerFrame, in + offset + done * fBytesPerFrame, run * fBytesPerFrame);
            done += run;
            advanceHead(run);
        }
        offset += t->frames[k].frReqCount;
    }
}

IOReturn PDUSBAudioEngine::submit(Transfer *t)
{
    IOUSBIsocCompletion c;
    IOReturn r;

    c.target = this;
    c.action = &PDUSBAudioEngine::transferDone;
    c.parameter = t;
    t->done = false;
    t->busy = true;
    OSIncrementAtomic(&fInFlight);
    retain();
    if (fInput)
        r = fPipe->Read(t->buffer, 0, fPacketsPerTransfer, t->frames, &c);
    else
        r = fPipe->Write(t->buffer, 0, fPacketsPerTransfer, t->frames, &c);
    if (r != kIOReturnSuccess) {
        t->busy = false;
        OSDecrementAtomic(&fInFlight);
        if (fLoggedErrors++ < 8)
            kLog("isochronous %s failed: 0x%x", fInput ? "read" : "write", r);
        release();
    }
    return r;
}

// the controller's thread: hand the transfer back and let the workloop do the rest
void PDUSBAudioEngine::transferDone(void *target, void *parameter, IOReturn status, UInt32 remaining)
{
    PDUSBAudioEngine *self = (PDUSBAudioEngine *)target;
    Transfer *t = (Transfer *)parameter;

    t->status = status;
    t->doneTime = mach_absolute_time();
    t->done = true;
    OSSynchronizeIO();
    t->busy = false;
    OSDecrementAtomic(&self->fInFlight);
    if (self->fDone)
        self->fDone->interruptOccurred(NULL, NULL, 0);
    self->release();
}

void PDUSBAudioEngine::completionsReady(OSObject *owner, IOInterruptEventSource *source, int count)
{
    PDUSBAudioEngine *self = OSDynamicCast(PDUSBAudioEngine, owner);
    UInt64 now = mach_absolute_time(), ns;

    if (!self || self->fGone || (!self->fRunning && !self->fIdleStream))
        return;
    UInt64 transferNs = (UInt64)self->fPacketsPerTransfer * 1000000000ULL / self->fPacketsPerSecond;
    UInt64 halfQueueNs = ((UInt64)kTransfers * transferNs) / 2;
    if (self->fRunning && self->fLastService) {
        absolutetime_to_nanoseconds(now - self->fLastService, &ns);
        if (ns / 1000 > self->fMaxGapUs)
            self->fMaxGapUs = (UInt32)(ns / 1000);
        if (ns > 2 * transferNs)
            self->fLateServices++;
    }
    self->fLastService = now;
    if (self->fRunning && self->fInFlight < self->fMinQueued)
        self->fMinQueued = self->fInFlight;

    bool wasEmpty = self->fRunning && self->fInFlight == 0;
    for (int i = 0; i < kTransfers; i++) {
        Transfer *t = &self->fTransfers[i];

        if (!t->done || t->busy)
            continue;
        t->done = false;
        if (t->status != kIOReturnSuccess && t->status != kIOReturnAborted && self->fLoggedErrors++ < 8)
            kLog("transfer finished with 0x%x", t->status);
        // after an underrun or deep stall, realign timestamps with the new refill burst rather than an old completion
        UInt64 at = mach_absolute_time();
        absolutetime_to_nanoseconds(at > t->doneTime ? at - t->doneTime : 0, &ns);
        if (self->fRunning && ns / 1000 > self->fMaxLatencyUs)
            self->fMaxLatencyUs = (UInt32)(ns / 1000);
        self->fClock = (wasEmpty || ns > halfQueueNs) ? at : t->doneTime;
        if (self->fInput && t->status != kIOReturnAborted)
            self->drainTransfer(t);
        self->fillTransfer(t);
        self->submit(t);
    }
    if (wasEmpty && self->fRunning && !self->fGone) {
        AbsoluteTime stamp = mach_absolute_time(), past;
        nanoseconds_to_absolutetime((UInt64)self->fHead * 1000000000ULL / self->fFormat.rate, &past);
        stamp -= past;
        self->takeTimeStamp(false, &stamp);
    }
    if (self->fFeedback.done && !self->fFeedback.busy) {
        self->fFeedback.done = false;
        self->handleFeedback();
        self->submitFeedback();
    }
}

// an async device reports its rate as samples per frame, 10.14 in three bytes at full speed, 16.16 at high speed
void PDUSBAudioEngine::submitFeedback()
{
    IOUSBIsocCompletion c;

    if (!fFeedbackPipe || !fFeedback.buffer)
        return;
    c.target = this;
    c.action = &PDUSBAudioEngine::transferDone;
    c.parameter = &fFeedback;
    fFeedback.frames[0].frReqCount = fHighSpeed ? 4 : 3;
    fFeedback.frames[0].frActCount = 0;
    fFeedback.frames[0].frStatus = 0;
    fFeedback.done = false;
    fFeedback.busy = true;
    OSIncrementAtomic(&fInFlight);
    retain();
    if (fFeedbackPipe->Read(fFeedback.buffer, 0, 1, fFeedback.frames, &c) != kIOReturnSuccess) {
        fFeedback.busy = false;
        OSDecrementAtomic(&fInFlight);
        release();
    }
}

void PDUSBAudioEngine::handleFeedback()
{
    const UInt8 *b = (const UInt8 *)fFeedback.buffer->getBytesNoCopy();
    UInt32 n = fFeedback.frames[0].frActCount, value;

    if (fFeedback.status != kIOReturnSuccess || n < 3)
        return;
    // high-speed feedback is 16.16 samples per microframe (4 bytes); full-speed is 10.14 per frame (3 bytes)
    value = (fHighSpeed && n >= 4)
        ? ((UInt32)b[0] | ((UInt32)b[1] << 8) | ((UInt32)b[2] << 16) | ((UInt32)b[3] << 24))
        : (((UInt32)b[0] | ((UInt32)b[1] << 8) | ((UInt32)b[2] << 16)) << 2);
    UInt32 nominal = (UInt32)(((UInt64)fFormat.rate << 16) / fPacketsPerSecond);
    UInt32 scaled = (fHighSpeed && fPacketsPerSecond < 8000)
        ? (UInt32)(((UInt64)value * 8000) / fPacketsPerSecond)
        : value;
    // prefer microframe-scaled value when data bInterval > 1 at high speed, or direct value if already per-packet
    UInt32 candidate = (scaled > nominal - nominal / 16 && scaled < nominal + nominal / 16) ? scaled : value;
    if (candidate > nominal - nominal / 16 && candidate < nominal + nominal / 16)
        fSamplesPerPacket = candidate;
}

void PDUSBAudioEngine::publishStats()
{
    setProperty("PDUSBAudioMaxServiceGapUs", fMaxGapUs, 32);
    setProperty("PDUSBAudioMinQueuedTransfers", (UInt32)(fMinQueued < 0 ? 0 : fMinQueued), 32);
    setProperty("PDUSBAudioQueuedTransfers", (UInt32)kTransfers, 32);
    setProperty("PDUSBAudioLateServices", fLateServices, 32);
    setProperty("PDUSBAudioMaxLatencyUs", fMaxLatencyUs, 32);
}

// The private gate serializes property changes with starts, stops and refills.
// USB completions return ownership in transferDone without taking this gate.
IOReturn PDUSBAudioEngine::gateAction(OSObject *owner, void *arg0, void *arg1, void *arg2, void *arg3)
{
    PDUSBAudioEngine *self = OSDynamicCast(PDUSBAudioEngine, owner);
    if (!self || self->fGone)
        return kIOReturnNoDevice;
    switch ((uintptr_t)arg0) {
        case kGateStart:
            return self->updateStream(true, self->fIdleStream);
        case kGateStop:
            return self->updateStream(false, self->fIdleStream);
        case kGateIdleOn:
        case kGateIdleOff: {
            if (self->fInput)
                return kIOReturnUnsupported;
            IOReturn r = self->updateStream(self->fRunning, (uintptr_t)arg0 == kGateIdleOn);
            self->setProperty("PDUSBAudioIdleStream", self->fIdleStream);
            return r;
        }
        case kGateShutdown:
            self->fGone = true;
            return self->updateStream(false, false);
        default:
            return kIOReturnBadArgument;
    }
}

IOReturn PDUSBAudioEngine::updateStream(bool running, bool idle)
{
    bool active = fRunning || fIdleStream;
    if (fRunning && !running)
        publishStats();
    if (!running && !idle) {
        fRunning = fIdleStream = false;
        return closeStream();
    }
    if (!active) {
        // A previous stop may have timed out. Do not reuse any of its transfers.
        if (fPipe && closeStream() != kIOReturnSuccess)
            return kIOReturnBusy;
        PDUSBAudio *device = OSDynamicCast(PDUSBAudio, getProvider());
        if (!device)
            return kIOReturnNoDevice;
        if (fInput)
            device->openOtherUnits();
        IOReturn r = device->selectStream(fStreamIndex, true, &fPipe, &fFeedbackPipe);
        if (r != kIOReturnSuccess)
            return r;
        fPipe->retain();
        if (fFeedbackPipe)
            fFeedbackPipe->retain();
        fFraction = 0;
        fSamplesPerPacket = (UInt32)(((UInt64)fFormat.rate << 16) / fPacketsPerSecond);
    }
    bool starting = running && !fRunning;
    fRunning = running;
    fIdleStream = idle;
    if (starting) {
        bzero(fRing, kRingFrames * fBytesPerFrame);
        fHead = 0;
        fMaxGapUs = fLateServices = fMaxLatencyUs = 0;
        fMinQueued = kTransfers;
        fLastService = 0;
        fClock = mach_absolute_time();
    }
    // A live stream switches between sound and silence on the next refill.
    if (!active) {
        for (int i = 0; i < kTransfers; i++)
            fillTransfer(&fTransfers[i]);
    }
    if (starting) {
        AbsoluteTime now = fClock, past;
        nanoseconds_to_absolutetime((UInt64)fHead * 1000000000ULL / fFormat.rate, &past);
        now -= past;
        takeTimeStamp(false, &now);
    }
    if (!active) {
        for (int i = 0; i < kTransfers; i++) {
            IOReturn r = submit(&fTransfers[i]);
            if (r != kIOReturnSuccess) {
                fRunning = fIdleStream = false;
                closeStream();
                return r;
            }
        }
        submitFeedback();
    }
    return kIOReturnSuccess;
}

IOReturn PDUSBAudioEngine::setProperties(OSObject *properties)
{
    OSDictionary *d = OSDynamicCast(OSDictionary, properties);
    OSBoolean *idle = d ? OSDynamicCast(OSBoolean, d->getObject("PDUSBAudioIdleStream")) : NULL;
    if (!idle)
        return super::setProperties(properties);
    if (!fAudioGate)
        return kIOReturnNoDevice;
    return fAudioGate->runAction(&PDUSBAudioEngine::gateAction,
                                 (void *)(uintptr_t)(idle->isTrue() ? kGateIdleOn : kGateIdleOff));
}

IOReturn PDUSBAudioEngine::performAudioEngineStart()
{
    if (!fAudioGate)
        return kIOReturnNoDevice;
    return fAudioGate->runAction(&PDUSBAudioEngine::gateAction, (void *)(uintptr_t)kGateStart);
}

IOReturn PDUSBAudioEngine::performAudioEngineStop()
{
    if (!fAudioGate || fGone)
        return kIOReturnSuccess;
    return fAudioGate->runAction(&PDUSBAudioEngine::gateAction, (void *)(uintptr_t)kGateStop);
}

// true once the controller has handed back every transfer
bool PDUSBAudioEngine::waitIdle(UInt32 ms)
{
    for (UInt32 waited = 0; waited < ms; waited++) {
        if (fInFlight <= 0)
            return true;
        IOSleep(1);
    }
    return fInFlight <= 0;
}

IOReturn PDUSBAudioEngine::closeStream()
{
    if (!fPipe)
        return kIOReturnSuccess;
    if (fGone || !waitIdle(100)) {
        for (int tries = 0; tries < (fGone ? 10 : 1) && fInFlight > 0; tries++) {
            fPipe->Abort();
            if (fFeedbackPipe)
                fFeedbackPipe->Abort();
            waitIdle(fGone ? 100 : 500);
        }
        if (fInFlight > 0) {
            kLog("abort timed out (%d pending)", (int)fInFlight);
            return kIOReturnTimeout;
        }
    }
    OSSafeReleaseNULL(fPipe);
    OSSafeReleaseNULL(fFeedbackPipe);
    PDUSBAudio *device = OSDynamicCast(PDUSBAudio, getProvider());
    if (device && !fGone)
        return device->selectStream(fStreamIndex, false, NULL, NULL);
    return kIOReturnSuccess;
}

void PDUSBAudioEngine::shutDown()
{
    if (fAudioGate && !fGone)
        fAudioGate->runAction(&PDUSBAudioEngine::gateAction, (void *)(uintptr_t)kGateShutdown);
}

void PDUSBAudioEngine::stop(IOService *provider)
{
    shutDown();
    super::stop(provider);
}

UInt32 PDUSBAudioEngine::getCurrentSampleFrame()
{
    return fHead;
}

IOReturn PDUSBAudioEngine::clipOutputSamples(const void *mixBuf, void *sampleBuf, UInt32 firstSampleFrame,
                                             UInt32 numSampleFrames, const IOAudioStreamFormat *streamFormat,
                                             IOAudioStream *audioStream)
{
    const float *in = (const float *)mixBuf;
    UInt32 ch = streamFormat->fNumChannels, first = firstSampleFrame * ch, n = numSampleFrames * ch;
    UInt32 width = streamFormat->fBitWidth / 8;
    UInt8 *out = (UInt8 *)sampleBuf + first * width;

    for (UInt32 i = 0; i < n; i++) {
        float s = in[first + i];

        if (s > 1.0f)
            s = 1.0f;
        else if (s < -1.0f)
            s = -1.0f;
        if (width == 2) {
            SInt16 v = (SInt16)(s * 32767.0f);
            out[0] = (UInt8)v;
            out[1] = (UInt8)(v >> 8);
        } else if (width == 3) {
            SInt32 v = (SInt32)(s * 8388607.0f);
            out[0] = (UInt8)v;
            out[1] = (UInt8)(v >> 8);
            out[2] = (UInt8)(v >> 16);
        } else if (width == 4) {
            double scaled = (double)s * 2147483647.0;
            SInt32 v = scaled >= 2147483647.0 ? 0x7fffffff : (scaled <= -2147483648.0 ? (SInt32)0x80000000 : (SInt32)scaled);
            // UAC Type I packs <32-bit samples MSB-aligned inside a 4-byte subslot
            if (streamFormat->fBitDepth < 32)
                v &= (SInt32)(~0U << (32 - streamFormat->fBitDepth));
            out[0] = (UInt8)v;
            out[1] = (UInt8)(v >> 8);
            out[2] = (UInt8)(v >> 16);
            out[3] = (UInt8)(v >> 24);
        }
        out += width;
    }
    return kIOReturnSuccess;
}

// the ring's integer samples to the floats a client reads, the destination starts at its first frame
IOReturn PDUSBAudioEngine::convertInputSamples(const void *sampleBuf, void *destBuf, UInt32 firstSampleFrame,
                                               UInt32 numSampleFrames, const IOAudioStreamFormat *streamFormat,
                                               IOAudioStream *audioStream)
{
    UInt32 ch = streamFormat->fNumChannels, n = numSampleFrames * ch;
    UInt32 width = streamFormat->fBitWidth / 8;
    const UInt8 *in = (const UInt8 *)sampleBuf + firstSampleFrame * ch * width;
    float *out = (float *)destBuf;

    for (UInt32 i = 0; i < n; i++, in += width) {
        if (width == 2) {
            out[i] = (SInt16)((UInt16)in[0] | ((UInt16)in[1] << 8)) / 32768.0f;
        } else if (width == 3) {
            UInt32 raw = ((UInt32)in[0] << 8) | ((UInt32)in[1] << 16) | ((UInt32)in[2] << 24);
            out[i] = (SInt32)raw / 2147483648.0f;
        } else if (width == 4) {
            UInt32 raw = (UInt32)in[0] | ((UInt32)in[1] << 8) | ((UInt32)in[2] << 16) | ((UInt32)in[3] << 24);
            out[i] = (SInt32)raw / 2147483648.0f;
        }
    }
    return kIOReturnSuccess;
}

#if TARGET_OS_OSX && TARGET_CPU_ARM64
bool PDUSBAudioEngine::driverDesiresHiResSampleIntervals(void)
{
    return true;
}
#endif

// every transfer holds a reference, so nothing here is still with the controller
void PDUSBAudioEngine::free()
{
    if (fAudioWorkLoop) {
        if (fDone)
            fAudioWorkLoop->removeEventSource(fDone);
        if (fAudioGate)
            fAudioWorkLoop->removeEventSource(fAudioGate);
    }
    if (fDone) {
        fDone->release();
        fDone = NULL;
    }
    if (fAudioGate) {
        fAudioGate->release();
        fAudioGate = NULL;
    }
    if (fAudioWorkLoop) {
        fAudioWorkLoop->release();
        fAudioWorkLoop = NULL;
    }
    for (int i = 0; i < kTransfers; i++) {
        if (fTransfers[i].buffer)
            fTransfers[i].buffer->release();
        fTransfers[i].buffer = NULL;
    }
    if (fFeedback.buffer)
        fFeedback.buffer->release();
    if (fStream)
        fStream->release();
    if (fRingMem)
        fRingMem->release();
    if (fPipe)
        fPipe->release();
    if (fFeedbackPipe)
        fFeedbackPipe->release();
    super::free();
}
