/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSFileHandle_h
#define NSFileHandle_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

@class NSArray, NSData, NSString;

@class NSURL, NSError;

NS_ASSUME_NONNULL_BEGIN


@interface NSFileHandle : NSObject

+ (NSFileHandle *)fileHandleForReadingAtPath:(NSString *)path;
+ (NSFileHandle *)fileHandleForWritingAtPath:(NSString *)path;
+ (NSFileHandle *)fileHandleForUpdatingAtPath:(NSString *)path;
+ (nullable NSFileHandle *)fileHandleForReadingFromURL:(NSURL *)url error:(NSError * _Nullable * _Nullable)error;
+ (nullable NSFileHandle *)fileHandleForWritingToURL:(NSURL *)url error:(NSError * _Nullable * _Nullable)error;
+ (nullable NSFileHandle *)fileHandleForUpdatingURL:(NSURL *)url error:(NSError * _Nullable * _Nullable)error;
+ (NSFileHandle *)fileHandleWithStandardInput;
+ (NSFileHandle *)fileHandleWithStandardOutput;
+ (NSFileHandle *)fileHandleWithStandardError;
+ (NSFileHandle *)fileHandleWithNullDevice;

@property (class, readonly, strong) NSFileHandle *standardInput;
@property (class, readonly, strong) NSFileHandle *standardOutput;
@property (class, readonly, strong) NSFileHandle *standardError;
@property (class, readonly, strong) NSFileHandle *nullDevice;

- (instancetype)initWithFileDescriptor:(int)fd;
- (instancetype)initWithFileDescriptor:(int)fd closeOnDealloc:(BOOL)closeOnDealloc;

- (int)fileDescriptor;

- (NSData *)availableData;
- (NSData *)readDataToEndOfFile;
- (NSData *)readDataOfLength:(NSUInteger)length;
- (void)writeData:(NSData *)data;

- (unsigned long long)offsetInFile;
- (unsigned long long)seekToEndOfFile;
- (void)seekToFileOffset:(unsigned long long)offset;
- (void)truncateFileAtOffset:(unsigned long long)offset;

- (void)synchronizeFile;
- (void)closeFile;

/* Posts NSFileHandleDataAvailableNotification on the run loop that registered
 * the wait, once the descriptor has something to read. */
- (void)waitForDataInBackgroundAndNotify;
- (void)readInBackgroundAndNotify;
- (void)readInBackgroundAndNotifyForModes:(nullable NSArray *)modes;
- (void)readToEndOfFileInBackgroundAndNotify;
- (void)readToEndOfFileInBackgroundAndNotifyForModes:(nullable NSArray *)modes;
- (void)acceptConnectionInBackgroundAndNotify;
- (void)acceptConnectionInBackgroundAndNotifyForModes:(nullable NSArray *)modes;

- (nullable NSData *)readDataToEndOfFileAndReturnError:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;
- (nullable NSData *)readDataUpToLength:(NSUInteger)length error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;
- (BOOL)writeData:(NSData *)data error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;
- (BOOL)getOffset:(unsigned long long *)offsetInFile error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;
- (BOOL)seekToEndReturningOffset:(unsigned long long * _Nullable)offsetInFile
                           error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;
- (BOOL)seekToOffset:(unsigned long long)offset error:(NSError * _Nullable * _Nullable)error;
- (BOOL)truncateAtOffset:(unsigned long long)offset error:(NSError * _Nullable * _Nullable)error;
- (BOOL)synchronizeAndReturnError:(NSError * _Nullable * _Nullable)error;
- (BOOL)closeAndReturnError:(NSError * _Nullable * _Nullable)error;

@property (nullable, copy) void (^readabilityHandler)(NSFileHandle *handle);
@property (nullable, copy) void (^writeabilityHandler)(NSFileHandle *handle);

@end

FOUNDATION_EXPORT NSString *const NSFileHandleDataAvailableNotification;
FOUNDATION_EXPORT NSString *const NSFileHandleReadCompletionNotification;
FOUNDATION_EXPORT NSString *const NSFileHandleNotificationDataItem;
FOUNDATION_EXPORT NSString *const NSFileHandleReadToEndOfFileCompletionNotification;
FOUNDATION_EXPORT NSString *const NSFileHandleConnectionAcceptedNotification;
FOUNDATION_EXPORT NSString *const NSFileHandleNotificationFileHandleItem;


NS_ASSUME_NONNULL_END

#endif /* NSFileHandle_h */
