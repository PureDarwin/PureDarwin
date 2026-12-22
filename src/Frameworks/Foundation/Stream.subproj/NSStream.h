/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef _FOUNDATION_NSSTREAM_H_
#define _FOUNDATION_NSSTREAM_H_

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>
#import <Foundation/NSRunLoop.h>

@class NSData, NSError, NSString, NSURL;
@protocol NSStreamDelegate;

NS_ASSUME_NONNULL_BEGIN


/* Values match CFStreamStatus one-for-one. NSStream is the CFReadStream /
 * CFWriteStream bridge, so they must not drift. */
typedef NS_ENUM(NSUInteger, NSStreamStatus) {
    NSStreamStatusNotOpen = 0,
    NSStreamStatusOpening = 1,
    NSStreamStatusOpen = 2,
    NSStreamStatusReading = 3,
    NSStreamStatusWriting = 4,
    NSStreamStatusAtEnd = 5,
    NSStreamStatusClosed = 6,
    NSStreamStatusError = 7
};

/* Values match CFStreamEventType one-for-one. The delegate is told of CF's
 * client events as they are. */
typedef NS_OPTIONS(NSUInteger, NSStreamEvent) {
    NSStreamEventNone = 0,
    NSStreamEventOpenCompleted = 1UL << 0,
    NSStreamEventHasBytesAvailable = 1UL << 1,
    NSStreamEventHasSpaceAvailable = 1UL << 2,
    NSStreamEventErrorOccurred = 1UL << 3,
    NSStreamEventEndEncountered = 1UL << 4
};

typedef NSString *NSStreamPropertyKey NS_TYPED_EXTENSIBLE_ENUM;

/* Aliased to CF's own key at load time rather than a matching string literal,
 * so the two can never drift apart. */
extern NSStreamPropertyKey NSStreamFileCurrentOffsetKey;
extern NSStreamPropertyKey const NSStreamDataWrittenToMemoryStreamKey;

@interface NSStream : NSObject

- (void)open;
- (void)close;

/* A stream is its own delegate until another is set. */
@property (nullable, assign) id <NSStreamDelegate> delegate;

- (nullable id)propertyForKey:(NSStreamPropertyKey)key;
- (BOOL)setProperty:(nullable id)property forKey:(NSStreamPropertyKey)key;

- (void)scheduleInRunLoop:(NSRunLoop *)aRunLoop forMode:(NSRunLoopMode)mode
    NS_SWIFT_NAME(schedule(in:forMode:));
- (void)removeFromRunLoop:(NSRunLoop *)aRunLoop forMode:(NSRunLoopMode)mode
    NS_SWIFT_NAME(remove(from:forMode:));

@property (readonly) NSStreamStatus streamStatus;
@property (nullable, readonly, copy) NSError *streamError;

@end

@interface NSInputStream : NSStream

/* For subclasses, which supply the stream themselves. NSInputStream's own
 * instances are CF read streams, made as +inputStreamWithData: makes them. */
- (instancetype)initWithData:(NSData *)data NS_DESIGNATED_INITIALIZER;

+ (instancetype)inputStreamWithData:(NSData *)data;
+ (instancetype)inputStreamWithFileAtPath:(NSString *)path;
+ (instancetype)inputStreamWithURL:(NSURL *)url;

- (NSInteger)read:(uint8_t *)buffer maxLength:(NSUInteger)length;
- (BOOL)getBuffer:(uint8_t * _Nullable * _Nonnull)buffer length:(NSUInteger *)len;
@property (readonly) BOOL hasBytesAvailable;

@end

@interface NSOutputStream : NSStream

/* For subclasses as -[NSInputStream initWithData:] is. NSOutputStream's own
 * instances are CF write streams into a growing buffer. */
- (instancetype)initToMemory NS_DESIGNATED_INITIALIZER;

+ (instancetype)outputStreamToMemory;
+ (instancetype)outputStreamToFileAtPath:(NSString *)path append:(BOOL)shouldAppend;
+ (instancetype)outputStreamWithURL:(NSURL *)url append:(BOOL)shouldAppend;

- (NSInteger)write:(const uint8_t *)buffer maxLength:(NSUInteger)length;
@property (readonly) BOOL hasSpaceAvailable;

@end

@protocol NSStreamDelegate <NSObject>
@optional
- (void)stream:(NSStream *)aStream handleEvent:(NSStreamEvent)eventCode
    NS_SWIFT_NAME(stream(_:handle:));
@end


NS_ASSUME_NONNULL_END

#endif /* _FOUNDATION_NSSTREAM_H_ */
