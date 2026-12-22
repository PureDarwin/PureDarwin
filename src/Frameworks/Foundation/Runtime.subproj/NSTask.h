/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSTask_h
#define NSTask_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

@class NSString, NSArray, NSDictionary, NSURL, NSError;

NS_ASSUME_NONNULL_BEGIN


FOUNDATION_EXPORT NSString * const NSTaskDidTerminateNotification;

typedef NS_ENUM(NSInteger, NSTaskTerminationReason) {
    NSTaskTerminationReasonExit = 1,
    NSTaskTerminationReasonUncaughtSignal = 2
};

@interface NSTask : NSObject {
    void (^_terminationHandler)(NSTask *);
    void *_exitSource;
    void *_launchRunLoop;
    NSString *_launchPath;
    NSArray *_arguments;
    NSDictionary *_environment;
    NSString *_currentDirectoryPath;
    id _standardInput;
    id _standardOutput;
    id _standardError;
    int _processIdentifier;
    int _terminationStatus;
    NSTaskTerminationReason _terminationReason;
    BOOL _isRunning;
    BOOL _hasTerminated;
    BOOL _hasNotified;
}

+ (NSTask *)launchedTaskWithLaunchPath:(NSString *)path arguments:(NSArray *)arguments;

+ (nullable NSTask *)launchedTaskWithExecutableURL:(NSURL *)url arguments:(NSArray *)arguments
                                             error:(NSError * _Nullable * _Nullable)error
                                terminationHandler:(nullable void (^)(NSTask *task))terminationHandler;

@property (nullable, copy) void (^terminationHandler)(NSTask *task);

- (void)setLaunchPath:(NSString *)path;
- (NSString *)launchPath;
- (void)setArguments:(NSArray *)arguments;
- (NSArray *)arguments;
- (void)setEnvironment:(NSDictionary *)environment;
- (NSDictionary *)environment;
- (void)setCurrentDirectoryPath:(NSString *)path;
- (NSString *)currentDirectoryPath;

- (void)setStandardInput:(id)input;
- (id)standardInput;
- (void)setStandardOutput:(id)output;
- (id)standardOutput;
- (void)setStandardError:(id)error;
- (id)standardError;

- (void)launch;
- (BOOL)launchAndReturnError:(NSError * _Nullable * _Nullable)error;
- (void)setExecutableURL:(NSURL *)url;
- (NSURL *)executableURL;
- (void)setCurrentDirectoryURL:(NSURL *)url;
- (NSURL *)currentDirectoryURL;
- (void)interrupt;
- (void)terminate;
- (BOOL)suspend;
- (BOOL)resume;

- (int)processIdentifier;
- (BOOL)isRunning;
- (int)terminationStatus;
- (NSTaskTerminationReason)terminationReason;

- (void)waitUntilExit;

@end


NS_ASSUME_NONNULL_END

#endif /* NSTask_h */
