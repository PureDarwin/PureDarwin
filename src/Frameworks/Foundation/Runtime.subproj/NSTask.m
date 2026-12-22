/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSTask.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSFileHandle.h>
#import <Foundation/NSPipe.h>
#import <Foundation/NSException.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSProcessInfo.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSError.h>
#include <CoreFoundation/CFRunLoop.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/wait.h>

NSString * const NSTaskDidTerminateNotification = @"NSTaskDidTerminateNotification";

extern char **environ;

/* Accepts what -setStandardOutput: takes: an NSFileHandle, or an NSPipe whose
 * matching end is used. */
static int _descriptorForStream(id stream, BOOL forWriting) {
    if (stream == nil) {
        return -1;
    }
    if ([stream isKindOfClass:[NSPipe class]]) {
        NSFileHandle *handle = forWriting ? [stream fileHandleForWriting]
                                          : [stream fileHandleForReading];
        return [handle fileDescriptor];
    }
    if ([stream isKindOfClass:[NSFileHandle class]]) {
        return [stream fileDescriptor];
    }
    return -1;
}

/* Builds a NULL-terminated char ** from an array of NSStrings. The strings are
 * strdup'd because the array may be released before the child is reaped. */
static char **_argvFromArray(NSArray *strings, NSString *first) {
    NSUInteger count = [strings count];
    NSUInteger extra = (first != nil) ? 1 : 0;
    char **argv = calloc(count + extra + 1, sizeof(char *));

    if (argv == NULL) {
        return NULL;
    }
    if (first != nil) {
        argv[0] = strdup([first UTF8String]);
    }
    for (NSUInteger i = 0; i < count; i++) {
        argv[i + extra] = strdup([[strings objectAtIndex:i] UTF8String]);
    }
    return argv;
}

static char **_envpFromDictionary(NSDictionary *environment) {
    if (environment == nil) {
        return NULL;
    }

    NSArray *keys = [environment allKeys];
    NSUInteger count = [keys count];
    char **envp = calloc(count + 1, sizeof(char *));

    if (envp == NULL) {
        return NULL;
    }
    for (NSUInteger i = 0; i < count; i++) {
        NSString *key = [keys objectAtIndex:i];
        NSString *entry = [NSString stringWithFormat:@"%@=%@", key,
                                                     [environment objectForKey:key]];
        envp[i] = strdup([entry UTF8String]);
    }
    return envp;
}

static void _freeStringVector(char **vector) {
    if (vector == NULL) {
        return;
    }
    for (char **p = vector; *p != NULL; p++) {
        free(*p);
    }
    free(vector);
}

// sets errno when it is not, a directory has the execute bit too
static BOOL _isExecutable(NSString *path) {
    struct stat status;

    if (access([path fileSystemRepresentation], X_OK) != 0 || stat([path fileSystemRepresentation], &status) != 0)
        return NO;
    if (!S_ISDIR(status.st_mode))
        return YES;
    errno = EACCES;
    return NO;
}

@implementation NSTask

+ (NSTask *)launchedTaskWithLaunchPath:(NSString *)path arguments:(NSArray *)arguments {
    NSTask *task = [[[self alloc] init] autorelease];

    [task setLaunchPath:path];
    [task setArguments:arguments];
    [task launch];
    return task;
}

+ (NSTask *)launchedTaskWithExecutableURL:(NSURL *)url arguments:(NSArray *)arguments error:(NSError **)error
                       terminationHandler:(void (^)(NSTask *task))terminationHandler {
    NSTask *task = [[[self alloc] init] autorelease];

    [task setExecutableURL:url];
    [task setArguments:arguments];
    [task setTerminationHandler:terminationHandler];
    return [task launchAndReturnError:error] ? task : nil;
}

- (instancetype)init {
    self = [super init];
    if (self != nil) {
        _processIdentifier = -1;
        _terminationStatus = 0;
        _terminationReason = NSTaskTerminationReasonExit;
    }
    return self;
}

- (void)dealloc {
    [_launchPath release];
    [_arguments release];
    [_environment release];
    [_currentDirectoryPath release];
    [_standardInput release];
    [_standardOutput release];
    [_standardError release];
    [_terminationHandler release];
    [super dealloc];
}

- (void (^)(NSTask *))terminationHandler {
    @synchronized (self) {
        return [[_terminationHandler retain] autorelease];
    }
}

- (void)setTerminationHandler:(void (^)(NSTask *))handler {
    @synchronized (self) {
        [_terminationHandler autorelease];
        _terminationHandler = [handler copy];
    }
}

- (void)setLaunchPath:(NSString *)path {
    [path retain];
    [_launchPath release];
    _launchPath = path;
}

- (NSString *)launchPath {
    return _launchPath;
}

- (void)setExecutableURL:(NSURL *)url {
    [self setLaunchPath:[url path]];
}

- (NSURL *)executableURL {
    return _launchPath != nil ? [NSURL fileURLWithPath:_launchPath] : nil;
}

- (void)setCurrentDirectoryURL:(NSURL *)url {
    [self setCurrentDirectoryPath:[url path]];
}

- (NSURL *)currentDirectoryURL {
    return _currentDirectoryPath != nil ? [NSURL fileURLWithPath:_currentDirectoryPath isDirectory:YES] : nil;
}

- (void)setArguments:(NSArray *)arguments {
    [arguments retain];
    [_arguments release];
    _arguments = arguments;
}

- (NSArray *)arguments {
    return _arguments;
}

- (void)setEnvironment:(NSDictionary *)environment {
    [environment retain];
    [_environment release];
    _environment = environment;
}

- (NSDictionary *)environment {
    return _environment;
}

- (void)setCurrentDirectoryPath:(NSString *)path {
    [path retain];
    [_currentDirectoryPath release];
    _currentDirectoryPath = path;
}

- (NSString *)currentDirectoryPath {
    return _currentDirectoryPath;
}

- (void)setStandardInput:(id)input {
    [input retain];
    [_standardInput release];
    _standardInput = input;
}

- (id)standardInput {
    return _standardInput;
}

- (void)setStandardOutput:(id)output {
    [output retain];
    [_standardOutput release];
    _standardOutput = output;
}

- (id)standardOutput {
    return _standardOutput;
}

- (void)setStandardError:(id)error {
    [error retain];
    [_standardError release];
    _standardError = error;
}

- (id)standardError {
    return _standardError;
}

- (void)launch {
    if (_launchPath == nil) {
        [NSException raise:NSInvalidArgumentException
                    format:@"NSTask launched with no launch path"];
        return;
    }
    if (_processIdentifier > 0) {
        [NSException raise:NSInvalidArgumentException
                    format:@"NSTask %@ was already launched", _launchPath];
        return;
    }
    if (!_isExecutable(_launchPath)) {
        [NSException raise:NSInvalidArgumentException
                    format:@"NSTask launch path %@ is not accessible", _launchPath];
        return;
    }

    /* argv/envp are built before the fork: only async-signal-safe calls may
     * run in the child, and posix_spawn has no chdir action here. */
    char **argv = _argvFromArray(_arguments, _launchPath);
    char **envp = _envpFromDictionary(_environment);
    const char *launchPath = [_launchPath fileSystemRepresentation];
    const char *workingDirectory = (_currentDirectoryPath != nil)
        ? [_currentDirectoryPath fileSystemRepresentation] : NULL;
    int stdinFd = _descriptorForStream(_standardInput, NO);
    int stdoutFd = _descriptorForStream(_standardOutput, YES);
    int stderrFd = _descriptorForStream(_standardError, YES);

    int highest = getdtablesize();

    // every descriptor but the three streams is closed at exec, a pipe's other end would keep it from ending
    if (highest > 65536)
        highest = 65536;

    pid_t pid = fork();

    if (pid == 0) {
        if (workingDirectory != NULL && chdir(workingDirectory) != 0) {
            _exit(127);
        }
        if (stdinFd >= 0)  { dup2(stdinFd,  STDIN_FILENO); }
        if (stdoutFd >= 0) { dup2(stdoutFd, STDOUT_FILENO); }
        if (stderrFd >= 0) { dup2(stderrFd, STDERR_FILENO); }

        for (int fd = STDERR_FILENO + 1; fd < highest; fd++)
            fcntl(fd, F_SETFD, FD_CLOEXEC);

        execve(launchPath, argv, envp != NULL ? envp : environ);
        _exit(127);
    }

    _freeStringVector(argv);
    _freeStringVector(envp);

    if (pid < 0) {
        [NSException raise:NSInvalidArgumentException
                    format:@"NSTask could not fork for %@: %s", _launchPath, strerror(errno)];
        return;
    }

    _processIdentifier = (int)pid;
    _isRunning = YES;
    _hasTerminated = NO;
    _launchRunLoop = (void *)CFRetain(CFRunLoopGetCurrent());
    [self _watchForExit];

    /* The parent holds its own copies of the pipe ends; close ours so the
     * child sees EOF when it is the only writer left. */
    if ([_standardOutput isKindOfClass:[NSPipe class]]) {
        [[_standardOutput fileHandleForWriting] closeFile];
    }
    if ([_standardError isKindOfClass:[NSPipe class]] && _standardError != _standardOutput) {
        [[_standardError fileHandleForWriting] closeFile];
    }
    if ([_standardInput isKindOfClass:[NSPipe class]]) {
        [[_standardInput fileHandleForReading] closeFile];
    }
}

// a running task stays alive until its exit has been seen
- (void)_watchForExit {
    dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)_processIdentifier,
        DISPATCH_PROC_EXIT, dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0));

    if (source == NULL)
        return;
    [self retain];
    _exitSource = (void *)source;
    dispatch_source_set_event_handler_f(source, _exitSeen);
    dispatch_source_set_cancel_handler_f(source, _exitSourceDone);
    dispatch_set_context(source, self);
    dispatch_resume(source);
}

static void _exitSeen(void *context) {
    @autoreleasepool {
        [(NSTask *)context _reapWaiting:YES];
    }
}

static void _exitSourceDone(void *context) {
    [(NSTask *)context release];
}

// once per run, by whichever thread collected the status
- (void)_didTerminate {
    void (^handler)(NSTask *) = [self terminationHandler];
    CFRunLoopRef runLoop = (CFRunLoopRef)_launchRunLoop;

    if (handler != nil)
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            handler(self);
        });
    CFRunLoopPerformBlock(runLoop, kCFRunLoopCommonModes, ^{
        _hasNotified = YES;
        [[NSNotificationCenter defaultCenter] postNotificationName:NSTaskDidTerminateNotification object:self];
    });
    CFRunLoopWakeUp(runLoop);
    // the block keeps the task, so the task must not keep the loop. The pointer is only compared from here on
    CFRelease(runLoop);
    if (_exitSource != NULL) {
        dispatch_source_cancel((dispatch_source_t)_exitSource);
        dispatch_release((dispatch_source_t)_exitSource);
        _exitSource = NULL;
    }
}

// -launch raises, this reports the same failures through the error
- (BOOL)launchAndReturnError:(NSError **)error {
    if (_launchPath == nil || !_isExecutable(_launchPath)) {
        if (error != NULL)
            *error = [NSError errorWithDomain:@"NSPOSIXErrorDomain" code:_launchPath == nil ? ENOENT : errno userInfo:nil];
        return NO;
    }
    @try {
        [self launch];
    } @catch (NSException *exception) {
        if (error != NULL)
            *error = [NSError errorWithDomain:@"NSPOSIXErrorDomain" code:EINVAL userInfo:nil];
        return NO;
    }
    return YES;
}

/* Reaps the child if it has exited. Returns YES once the exit status is known. */
- (BOOL)_reapWaiting:(BOOL)block {
    @synchronized (self) {
        int status = 0;
        pid_t result;

        if (_hasTerminated)
            return YES;
        if (_processIdentifier < 0)
            return NO;
        do {
            result = waitpid((pid_t)_processIdentifier, &status, block ? 0 : WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == 0)
            return NO;
        // someone else collected the status when the call fails, the task has ended all the same
        if (result > 0 && WIFSIGNALED(status)) {
            _terminationStatus = WTERMSIG(status);
            _terminationReason = NSTaskTerminationReasonUncaughtSignal;
        } else if (result > 0) {
            _terminationStatus = WEXITSTATUS(status);
            _terminationReason = NSTaskTerminationReasonExit;
        }
        _isRunning = NO;
        _hasTerminated = YES;
    }
    [self _didTerminate];
    return YES;
}

- (void)interrupt {
    if (_processIdentifier > 0 && !_hasTerminated) {
        kill((pid_t)_processIdentifier, SIGINT);
    }
}

- (void)terminate {
    if (_processIdentifier > 0 && !_hasTerminated) {
        kill((pid_t)_processIdentifier, SIGTERM);
    }
}

- (BOOL)suspend {
    if (_processIdentifier > 0 && !_hasTerminated) {
        return kill((pid_t)_processIdentifier, SIGSTOP) == 0;
    }
    return NO;
}

- (BOOL)resume {
    if (_processIdentifier > 0 && !_hasTerminated) {
        return kill((pid_t)_processIdentifier, SIGCONT) == 0;
    }
    return NO;
}

- (int)processIdentifier {
    return _processIdentifier;
}

- (BOOL)isRunning {
    if (_isRunning) {
        [self _reapWaiting:NO];
    }
    return _isRunning;
}

- (int)terminationStatus {
    if ([self isRunning])
        [NSException raise:NSInvalidArgumentException format:@"*** -[NSTask terminationStatus]: task still running"];
    return _terminationStatus;
}

- (NSTaskTerminationReason)terminationReason {
    return _terminationReason;
}

// polls the run loop in the default mode, so timers and notifications go on meanwhile
- (void)waitUntilExit {
    BOOL isLaunchThread = _launchRunLoop == (void *)CFRunLoopGetCurrent();

    if (_processIdentifier < 0)
        return;
    while ([self isRunning] || isLaunchThread && !_hasNotified) {
        BOOL hasEnded = _hasTerminated;

        // an empty run loop returns at once, and has no notification left to give after the exit
        if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, true) == kCFRunLoopRunFinished) {
            if (hasEnded)
                break;
            usleep(2000);
        }
    }
}

@end
