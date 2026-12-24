/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSProxy_h
#define NSProxy_h

#import <Foundation/NSObject.h>

@class NSInvocation, NSMethodSignature, NSString;

NS_ASSUME_NONNULL_BEGIN


/* A root class, like NSObject: it deliberately implements almost nothing so
 * that messages fall through to -forwardInvocation:. */
__attribute__((objc_root_class))
@interface NSProxy <NSObject> {
    Class isa;
}

+ (id)alloc;
+ (id)allocWithZone:(NSZone *)zone;
+ (Class)class;
+ (BOOL)respondsToSelector:(SEL)selector;

- (void)dealloc;
- (void)finalize;

- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector;
- (void)forwardInvocation:(NSInvocation *)invocation;
- (void)doesNotRecognizeSelector:(SEL)selector;

- (NSString *)description;
- (NSString *)debugDescription;

@end


// forwards only the messages of one protocol to its target, any other raises
@interface NSProtocolChecker : NSProxy {
    id _target;
    Protocol *_protocol;
}

+ (instancetype)protocolCheckerWithTarget:(NSObject *)anObject protocol:(Protocol *)aProtocol;
- (instancetype)initWithTarget:(NSObject *)anObject protocol:(Protocol *)aProtocol;

@property (readonly, retain) Protocol *protocol;
@property (nullable, readonly, retain) NSObject *target;

@end


NS_ASSUME_NONNULL_END

#endif /* NSProxy_h */
