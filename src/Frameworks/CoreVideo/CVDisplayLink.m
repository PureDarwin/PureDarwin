// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <CoreVideo/CVDisplayLink.h>

#include <mach/mach_time.h>
#include <pthread.h>

extern CGDirectDisplayID CGMainDisplayID(void);

// the callback runs on the link's own thread at 60 Hz, as on macOS, so an app may block its main thread
// (MoltenVK's vkcube renders from it). Times are host time and a 60 Hz video clock

enum {
    pdTimeScale = 6000,
    pdRefreshPeriod = 100,
    pdTimeStampValid = (1 << 0) | (1 << 1) | (1 << 3) | (1 << 4),
};

@interface CVDisplayLink : NSObject {
@public
    CVDisplayLinkOutputCallback _callback;
    void *_userInfo;
    pthread_t _thread;
    volatile BOOL _running;
    // a stop then a start makes a new thread, the old one sees the generation change and leaves
    volatile unsigned _generation;
    CGDirectDisplayID _display;
    // held while the callback runs, so a stop can wait for it
    pthread_mutex_t _callbackLock;
}

@end

static uint64_t displayLinkPeriod(void) {
    mach_timebase_info_data_t timebase;
    mach_timebase_info(&timebase);
    return (uint64_t)(1e9 / 60.0 * timebase.denom / timebase.numer);
}

static void fillTimeStamp(CVTimeStamp *t, uint64_t hostTime, uint64_t period) {
    memset(t, 0, sizeof *t);
    t->videoTimeScale = pdTimeScale;
    t->videoTime = (int64_t)(hostTime / period) * pdRefreshPeriod;
    t->hostTime = hostTime;
    t->rateScalar = 1.0;
    t->videoRefreshPeriod = pdRefreshPeriod;
    t->flags = pdTimeStampValid;
}

static void *displayLinkThread(void *arg) {
    CVDisplayLink *link = arg;
    uint64_t period = displayLinkPeriod();
    uint64_t frameTime = mach_absolute_time() / period * period;
    unsigned generation = link->_generation;

    while (link->_running && link->_generation == generation) {
        CVTimeStamp now, out;
        CVOptionFlags flagsOut = 0;

        frameTime += period;
        mach_wait_until(frameTime);
        if (!link->_running || link->_generation != generation)
            break;
        fillTimeStamp(&now, mach_absolute_time(), period);
        fillTimeStamp(&out, frameTime + period, period);

        pthread_mutex_lock(&link->_callbackLock);
        if (link->_running && link->_generation == generation && link->_callback != NULL) {
            NSAutoreleasePool *pool = [NSAutoreleasePool new];
            link->_callback(link, &now, &out, 0, &flagsOut, link->_userInfo);
            [pool release];
        }
        pthread_mutex_unlock(&link->_callbackLock);
    }
    [link release];
    return NULL;
}

@implementation CVDisplayLink

-init {
    if ((self = [super init]) != nil)
        pthread_mutex_init(&_callbackLock, NULL);
    return self;
}

-(void)dealloc {
    _running = NO;
    pthread_mutex_destroy(&_callbackLock);
    [super dealloc];
}

-(CVReturn)start {
    _generation++;
    _running = YES;
    // the thread holds the link until it notices the stop
    [self retain];
    if (pthread_create(&_thread, NULL, displayLinkThread, self) != 0) {
        _running = NO;
        [self release];
        return kCVReturnAllocationFailed;
    }
    pthread_detach(_thread);
    return kCVReturnSuccess;
}

// as on macOS a stop returns once a callback in progress has finished, so the caller may free what it uses
-(void)stop {
    _running = NO;
    if (!pthread_equal(pthread_self(), _thread)) {
        pthread_mutex_lock(&_callbackLock);
        pthread_mutex_unlock(&_callbackLock);
    }
}

CVReturn CVDisplayLinkCreateWithActiveCGDisplays(CVDisplayLinkRef *result) {
    if (result == NULL)
        return kCVReturnInvalidArgument;

    *result = [[CVDisplayLink alloc] init];
    if (*result == nil)
        return kCVReturnAllocationFailed;
    (*result)->_display = CGMainDisplayID();
    return kCVReturnSuccess;
}

CVReturn CVDisplayLinkCreateWithCGDisplay(CGDirectDisplayID displayID, CVDisplayLinkRef *result) {
    if (result == NULL)
        return kCVReturnInvalidArgument;
    // every display runs off the one 60 Hz clock
    if (displayID != CGMainDisplayID()) {
        *result = nil;
        return kCVReturnInvalidDisplay;
    }
    return CVDisplayLinkCreateWithActiveCGDisplays(result);
}

CGDirectDisplayID CVDisplayLinkGetCurrentCGDisplay(CVDisplayLinkRef self) {
    return self != nil ? self->_display : 0;
}

CVReturn CVDisplayLinkSetCurrentCGDisplay(CVDisplayLinkRef self, CGDirectDisplayID displayID) {
    if (self == nil)
        return kCVReturnInvalidArgument;
    if (displayID != CGMainDisplayID())
        return kCVReturnInvalidDisplay;
    self->_display = displayID;
    return kCVReturnSuccess;
}

CVTime CVDisplayLinkGetNominalOutputVideoRefreshPeriod(CVDisplayLinkRef self) {
    if (self == nil)
        return (CVTime){ 0, 0, kCVTimeIsIndefinite };
    return (CVTime){ pdRefreshPeriod, pdTimeScale, 0 };
}

// the link ticks on its timer at the nominal period, so that is also the measured one, in seconds
double CVDisplayLinkGetActualOutputVideoRefreshPeriod(CVDisplayLinkRef self) {
    if (self == nil)
        return 0;
    return (double)pdRefreshPeriod / (double)pdTimeScale;
}

CVReturn CVDisplayLinkSetOutputCallback(CVDisplayLinkRef self,
    CVDisplayLinkOutputCallback callback, void *userInfo) {
    if (self == nil || callback == NULL)
        return kCVReturnInvalidArgument;

    self->_callback = callback;
    self->_userInfo = userInfo;
    return kCVReturnSuccess;
}

CVReturn CVDisplayLinkSetCurrentCGDisplayFromOpenGLContext(CVDisplayLinkRef self,
    CGLContextObj cglContext, CGLPixelFormatObj cglPixelFormat) {
    if (self == nil)
        return kCVReturnInvalidArgument;

    return kCVReturnSuccess;
}

CVReturn CVDisplayLinkStart(CVDisplayLinkRef self) {
    if (self == nil)
        return kCVReturnInvalidArgument;
    if (CVDisplayLinkIsRunning(self))
        return kCVReturnDisplayLinkAlreadyRunning;

    if (self->_callback == NULL)
        return kCVReturnDisplayLinkCallbacksNotSet;
    return [self start];
}

CVReturn CVDisplayLinkStop(CVDisplayLinkRef self) {
    if (self == nil)
        return kCVReturnInvalidArgument;
    if (!CVDisplayLinkIsRunning(self))
        return kCVReturnDisplayLinkNotRunning;

    [self stop];
    return kCVReturnSuccess;
}

Boolean CVDisplayLinkIsRunning(CVDisplayLinkRef self) {
    return self != nil && self->_running;
}

CVDisplayLinkRef CVDisplayLinkRetain(CVDisplayLinkRef self) {
    return [self retain];
}

void CVDisplayLinkRelease(CVDisplayLinkRef self) {
    [self release];
}

@end

// The query and callbacks share the host-time epoch.
CVReturn CVDisplayLinkGetCurrentTime(CVDisplayLinkRef link, CVTimeStamp *outTime)
{
    if (link == NULL || outTime == NULL)
        return kCVReturnInvalidArgument;
    fillTimeStamp(outTime, mach_absolute_time(), displayLinkPeriod());
    return kCVReturnSuccess;
}

typedef CVReturn (^PDDisplayLinkOutputHandler)(CVDisplayLinkRef, const CVTimeStamp *, const CVTimeStamp *, CVOptionFlags, CVOptionFlags *);

static CVReturn handlerTrampoline(CVDisplayLinkRef link, const CVTimeStamp *now, const CVTimeStamp *outputTime,
    CVOptionFlags flagsIn, CVOptionFlags *flagsOut, void *context) {
    return ((PDDisplayLinkOutputHandler)context)(link, now, outputTime, flagsIn, flagsOut);
}

// the handler becomes the callback's context, kept for the life of the process like the link that calls it
CVReturn CVDisplayLinkSetOutputHandler(CVDisplayLinkRef self, PDDisplayLinkOutputHandler handler) {
    if (self == nil || handler == nil)
        return kCVReturnInvalidArgument;
    return CVDisplayLinkSetOutputCallback(self, handlerTrampoline, [handler copy]);
}

// host time is mach_absolute_time, so its frequency is the ticks per second of the timebase
double CVGetHostClockFrequency(void) {
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    return 1e9 * (double)tb.denom / (double)tb.numer;
}
