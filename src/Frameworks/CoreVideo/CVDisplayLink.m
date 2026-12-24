// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <CoreVideo/CVDisplayLink.h>

#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>

extern CGDirectDisplayID CGMainDisplayID(void);

// the callback runs on the link's own thread at 60 Hz, as on macOS, so an app may block its main thread
// (MoltenVK's vkcube renders from it). Times are host time and a 60 Hz video clock

enum {
    pdTimeScale = 6000,
    pdRefreshPeriod = 100,
    pdTimeStampValid = (1 << 0) | (1 << 1) | (1 << 3) | (1 << 4),
};

// One start of a link and its thread, which owns a reference. The link itself is not retained by the thread, so its last
// release ends the callbacks: SDL frees what its callback uses right after that, without a stop
typedef struct {
    // held while the callback runs, so a stop can wait for it
    pthread_mutex_t lock;
    pthread_t thread;
    _Atomic int references;
    _Atomic BOOL stopped;
    CVDisplayLink *link;
} PDLinkRun;

@interface CVDisplayLink : NSObject {
@public
    CVDisplayLinkOutputCallback _callback;
    void *_userInfo;
    _Atomic(PDLinkRun *) _run;
    CGDirectDisplayID _display;
}

@end

static void releaseRun(PDLinkRun *run) {
    if (atomic_fetch_sub(&run->references, 1) != 1)
        return;
    pthread_mutex_destroy(&run->lock);
    free(run);
}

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
    PDLinkRun *run = arg;
    uint64_t period = displayLinkPeriod();
    uint64_t frameTime = mach_absolute_time() / period * period;

    while (!run->stopped) {
        CVTimeStamp now, out;
        CVOptionFlags flagsOut = 0;

        frameTime += period;
        mach_wait_until(frameTime);
        fillTimeStamp(&now, mach_absolute_time(), period);
        fillTimeStamp(&out, frameTime + period, period);

        pthread_mutex_lock(&run->lock);
        // the link is alive here, its -dealloc stops the run first and that waits for the lock
        if (!run->stopped && run->link->_callback != NULL) {
            NSAutoreleasePool *pool = [NSAutoreleasePool new];
            run->link->_callback(run->link, &now, &out, 0, &flagsOut, run->link->_userInfo);
            [pool release];
        }
        pthread_mutex_unlock(&run->lock);
    }
    releaseRun(run);
    return NULL;
}

@implementation CVDisplayLink

-(void)dealloc {
    [self stop];
    [super dealloc];
}

-(CVReturn)start {
    PDLinkRun *run = calloc(1, sizeof(PDLinkRun));

    if (run == NULL)
        return kCVReturnAllocationFailed;
    pthread_mutex_init(&run->lock, NULL);
    run->references = 2;
    run->link = self;
    // the thread's first look at the run waits until it is all filled in
    pthread_mutex_lock(&run->lock);
    if (pthread_create(&run->thread, NULL, displayLinkThread, run) != 0) {
        pthread_mutex_unlock(&run->lock);
        run->references = 1;
        releaseRun(run);
        return kCVReturnAllocationFailed;
    }
    pthread_detach(run->thread);
    atomic_store(&_run, run);
    pthread_mutex_unlock(&run->lock);
    return kCVReturnSuccess;
}

// as on macOS a stop returns once a callback in progress has finished, so the caller may free what it uses
-(void)stop {
    PDLinkRun *run = atomic_exchange(&_run, NULL);

    if (run == NULL)
        return;
    run->stopped = YES;
    if (!pthread_equal(pthread_self(), run->thread)) {
        pthread_mutex_lock(&run->lock);
        pthread_mutex_unlock(&run->lock);
    }
    releaseRun(run);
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
    return self != nil && atomic_load(&self->_run) != NULL;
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
