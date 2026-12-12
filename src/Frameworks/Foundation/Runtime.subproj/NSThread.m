/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include <execinfo.h>
#include <CoreFoundation/CFObjCMessage.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSThread-Private.h>
#import <Foundation/NSAutoreleasePool.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSString.h>
#import <Foundation/NSObjCRuntime.h>
#import <Foundation/NSOperation.h>

#include <CoreFoundation/CFRunLoop.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdlib.h>

static pthread_key_t threadKey;
static pthread_once_t threadKeyOnce = PTHREAD_ONCE_INIT;
static pthread_t mainPthread;
static NSThread *mainThread;
// set once the first NSThread is started, never cleared
static BOOL multiThreaded;

typedef struct {
    SEL selector;
    id target;
    id object;
} NSThreadStartInfo;

static void destroyThread(void *value) {
    [(id)value release];
}

static void createThreadKey(void) {
    pthread_key_create(&threadKey, destroyThread);
    mainPthread = pthread_self();
}

__attribute__((constructor))
static void initializeThreadKey(void) {
    pthread_once(&threadKeyOnce, createThreadKey);
}

static void *startDetachedThread(void *context) {
    NSThreadStartInfo *info = context;
    NSAutoreleasePool *pool = [NSAutoreleasePool new];

    [NSThread currentThread];
    CF_PERFORM1(info->target, info->selector,
        info->object);

    [info->object release];
    [info->target release];
    free(info);
    [pool drain];
    return NULL;
}

@implementation NSThread

- (instancetype)init {
    self = [super init];
    if (self == nil)
        return nil;

    _dictionary = [NSMutableDictionary new];
    _sharedDictionary = [NSMutableDictionary new];
    return self;
}

- (void)dealloc {
    [_dictionary release];
    [_sharedDictionary release];
    [_name release];
    [_block release];
    [super dealloc];
}

+ (NSThread *)currentThread {
    pthread_once(&threadKeyOnce, createThreadKey);

    NSThread *thread = pthread_getspecific(threadKey);
    if (thread == nil) {
        thread = [NSThread new];
        thread->_main = pthread_equal(pthread_self(), mainPthread);
        pthread_setspecific(threadKey, thread);
        if (thread->_main)
            mainThread = thread;
    }
    return thread;
}

+ (NSThread *)mainThread {
    if (mainThread == nil)
        [self currentThread];
    return mainThread;
}

+ (BOOL)isMainThread {
    return [[self currentThread] isMainThread];
}


/* The object form of a thread. -start runs the target on a detached pthread and
 * flips the flags a caller polls with -isExecuting/-isFinished; there is no
 * pre-emptive cancel, so -cancel only records the request, as Cocoa's does. */
static void *startThreadObject(void *context) {
    NSThread *thread = (NSThread *)context;
    NSAutoreleasePool *pool = [NSAutoreleasePool new];

    [thread __runThreadBody];
    [pool drain];
    [thread release];
    return NULL;
}

- (instancetype)initWithTarget:(id)target selector:(SEL)selector object:(id)argument {
    if ((self = [self init]) != nil) {
        _target = [target retain];
        _argument = [argument retain];
        _selector = selector;
    }
    return self;
}

- (instancetype)initWithBlock:(void (^)(void))block {
    if ((self = [self init]) != nil)
        _block = [block copy];
    return self;
}

/* What a thread runs: its block, else its target and selector. A subclass overrides it, as Cocoa's do. */
- (void)main {
    if (_block != NULL) {
        _block();
    } else if (_target != nil && _selector != NULL) {
        CF_PERFORM1(_target, _selector, _argument);
    }
}

- (void)__runThreadBody {
    _executing = YES;

    [self main];

    _executing = NO;
    _finished = YES;

    [_block release];
    _block = NULL;
    [_argument release];
    _argument = nil;
    [_target release];
    _target = nil;
}

- (void)start {
    if (_executing || _finished) {
        return;
    }

    pthread_t thread;

    /* Retained for the thread's lifetime; startThreadObject releases it. */
    [self retain];

    if (pthread_create(&thread, NULL, startThreadObject, self) != 0) {
        [self release];
        _finished = YES;
        return;
    }
    multiThreaded = YES;
    pthread_detach(thread);
}

- (void)cancel {
    _cancelled = YES;
}

- (BOOL)isExecuting {
    return _executing;
}

- (BOOL)isFinished {
    return _finished;
}

- (BOOL)isCancelled {
    return _cancelled;
}

// thread names are advisory
- (NSString *)name {
    return _name;
}

- (void)setName:(NSString *)name {
    if (_name == name) {
        return;
    }
    [_name release];
    _name = [name copy];
}


+ (void)detachNewThreadSelector:(SEL)selector
                       toTarget:(id)target
                     withObject:(id)object {
    NSThreadStartInfo *info = calloc(1, sizeof(*info));
    if (info == NULL)
        return;

    info->selector = selector;
    info->target = [target retain];
    info->object = [object retain];

    pthread_t thread;
    if (pthread_create(&thread, NULL, startDetachedThread, info) != 0) {
        [info->object release];
        [info->target release];
        free(info);
        return;
    }
    multiThreaded = YES;
    pthread_detach(thread);
}

+ (void)detachNewThreadWithBlock:(void (^)(void))block {
    NSThread *thread = [[NSThread alloc] initWithBlock:block];
    [thread start];
    [thread release];
}

+ (BOOL)isMultiThreaded {
    return multiThreaded;
}

// the caller's stack, without this method's own frame
+ (NSArray *)callStackReturnAddresses {
    void *frames[128];
    int count = backtrace(frames, 128);
    NSMutableArray *addresses = [NSMutableArray arrayWithCapacity:count > 0 ? (NSUInteger)count : 0];

    for (int i = 1; i < count; i++)
        [addresses addObject:[NSNumber numberWithUnsignedLongLong:(unsigned long long)(uintptr_t)frames[i]]];
    return addresses;
}

+ (NSArray *)callStackSymbols {
    void *frames[128];
    int count = backtrace(frames, 128);
    char **names = count > 0 ? backtrace_symbols(frames, count) : NULL;
    NSMutableArray *symbols = [NSMutableArray arrayWithCapacity:count > 0 ? (NSUInteger)count : 0];

    if (names == NULL)
        return symbols;
    for (int i = 1; i < count; i++) {
        NSString *symbol = [NSString stringWithUTF8String:names[i]];

        if (symbol != nil)
            [symbols addObject:symbol];
    }
    free(names);
    return symbols;
}

- (BOOL)isMainThread {
    return _main;
}

- (NSMutableDictionary *)threadDictionary {
    return _dictionary;
}

- (NSMutableDictionary *)sharedDictionary {
    return _sharedDictionary;
}

// the setter Cocotron uses for the per-thread singletons, nil removes the entry
- (void)setSharedObject:(id)object forClassName:(NSString *)className {
    if (object == nil)
        [_sharedDictionary removeObjectForKey:className];
    else
        [_sharedDictionary setObject:object forKey:className];
}

@end

NSThread *NSCurrentThread(void) {
    return [NSThread currentThread];
}

id NSThreadSharedInstance(NSString *className) {
    NSThread *thread = [NSThread currentThread];
    NSMutableDictionary *shared = [thread sharedDictionary];
    id instance = [shared objectForKey:className];

    if (instance == nil) {
        Class cls = NSClassFromString(className);

        if (cls == Nil) {
            return nil;
        }
        instance = [[cls alloc] init];
        [shared setObject:instance forKey:className];
    }
    return instance;
}

id NSThreadSharedInstanceDoNotCreate(NSString *className) {
    return [[[NSThread currentThread] sharedDictionary] objectForKey:className];
}


@implementation NSObject (NSThreadPerformAdditions)

- (void)performSelectorOnMainThread:(SEL)selector
                         withObject:(id)object
                      waitUntilDone:(BOOL)wait {
    if (selector == NULL) {
        return;
    }

    CFRunLoopRef main = CFRunLoopGetMain();

    /* Already there, or no main run loop to hop to: just call it. Hopping in
     * the first case would deadlock a waitUntilDone:YES against itself. */
    if (main == NULL || [NSThread isMainThread]) {
        CF_PERFORM1(self, selector, object);
        return;
    }

    /* The block holds plain pointers, no objects: a block's own copy and dispose of captured objects then has
     * nothing to count, the retains here and the releases in the call are the whole story. */
    if (!wait) {
        struct PDPerformCall {
            void *target;
            void *argument;
            SEL selector;
        } *call = malloc(sizeof(*call));

        call->target = [self retain];
        call->argument = [object retain];
        call->selector = selector;
        CFRunLoopPerformBlock(main, kCFRunLoopCommonModes, ^{
            @try {
                CF_PERFORM1((id)call->target, call->selector, (id)call->argument);
            } @finally {
                [(id)call->argument release];
                [(id)call->target release];
                free(call);
            }
        });
        CFRunLoopWakeUp(main);
        return;
    }

    // the waiter and the main thread meet on a plain mutex and condition, so no object's count is shared between them
    struct PDWaitState {
        pthread_mutex_t lock;
        pthread_cond_t finished;
        BOOL isFinished;
    } *state = calloc(1, sizeof(*state));

    pthread_mutex_init(&state->lock, NULL);
    pthread_cond_init(&state->finished, NULL);
    void *waitTarget = self, *waitArgument = object;

    CFRunLoopPerformBlock(main, kCFRunLoopCommonModes, ^{
        // the waiting thread goes on even when the call raises, and keeps the target and argument alive meanwhile
        @try {
            CF_PERFORM1((id)waitTarget, selector, (id)waitArgument);
        } @finally {
            pthread_mutex_lock(&state->lock);
            state->isFinished = YES;
            pthread_cond_signal(&state->finished);
            pthread_mutex_unlock(&state->lock);
        }
    });
    CFRunLoopWakeUp(main);

    pthread_mutex_lock(&state->lock);
    while (!state->isFinished)
        pthread_cond_wait(&state->finished, &state->lock);
    pthread_mutex_unlock(&state->lock);
    pthread_cond_destroy(&state->finished);
    pthread_mutex_destroy(&state->lock);
    free(state);
}

// the modes are not told apart, the common modes serve every one
- (void)performSelectorOnMainThread:(SEL)selector
                         withObject:(id)object
                      waitUntilDone:(BOOL)wait
                              modes:(NSArray *)modes {
    [self performSelectorOnMainThread:selector withObject:object waitUntilDone:wait];
}

- (NSQualityOfService)qualityOfService {
    NSNumber *n = [[self threadDictionary] objectForKey:@"_pd_qualityOfService"];
    return n ? (NSQualityOfService)[n integerValue] : NSQualityOfServiceDefault;
}

- (void)setQualityOfService:(NSQualityOfService)qos {
    [[self threadDictionary] setObject:[NSNumber numberWithInteger:qos] forKey:@"_pd_qualityOfService"];
}

- (void)performSelectorInBackground:(SEL)selector withObject:(id)object {
    [NSThread detachNewThreadSelector:selector toTarget:self withObject:object];
}

@end

// thread priority, 0.0 to 1.0 with 0.5 the default. It is recorded per thread and
// the current thread's is mapped onto its scheduling priority
@implementation NSThread (PDThreadPriority)

static BOOL PDApplyPriority(double priority) {
#ifdef __EMSCRIPTEN__
    // the browser has no thread priorities
    (void)priority;
    return NO;
#endif
    struct sched_param param;
    int policy;
    if (pthread_getschedparam(pthread_self(), &policy, &param) != 0)
        return NO;
    int lo = sched_get_priority_min(policy), hi = sched_get_priority_max(policy);
    if (priority < 0) priority = 0;
    if (priority > 1) priority = 1;
    param.sched_priority = lo + (int)((hi - lo) * priority + 0.5);
    return pthread_setschedparam(pthread_self(), policy, &param) == 0;
}

- (double)threadPriority {
    NSNumber *n = [[self threadDictionary] objectForKey:@"_pd_threadPriority"];
    return n ? [n doubleValue] : 0.5;
}

- (void)setThreadPriority:(double)priority {
    [[self threadDictionary] setObject:[NSNumber numberWithDouble:priority] forKey:@"_pd_threadPriority"];
    if (self == [NSThread currentThread])
        PDApplyPriority(priority);
}

+ (double)threadPriority {
    return [[NSThread currentThread] threadPriority];
}

+ (BOOL)setThreadPriority:(double)priority {
    [[[NSThread currentThread] threadDictionary] setObject:[NSNumber numberWithDouble:priority] forKey:@"_pd_threadPriority"];
    return PDApplyPriority(priority);
}

@end
