/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSProxy.h>
#import <Foundation/NSInvocation.h>
#import <Foundation/NSString.h>
#import <Foundation/NSException.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <objc/objc-internal.h>
#include <stdlib.h>

@implementation NSProxy

+ (id)alloc {
    return [self allocWithZone:NULL];
}

+ (id)allocWithZone:(NSZone *)zone {
    return class_createInstance(self, 0);
}

+ (Class)class {
    return self;
}

+ (BOOL)respondsToSelector:(SEL)selector {
    return class_respondsToSelector(object_getClass(self), selector);
}

- (void)dealloc {
    object_dispose(self);
}

- (void)finalize {
}

/* Subclasses must answer both of these; the base class cannot know what the
 * proxy stands for. */
- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    [NSException raise:NSInvalidArgumentException
                format:@"%s must override -methodSignatureForSelector:",
                       class_getName(object_getClass(self))];
    return nil;
}

- (void)forwardInvocation:(NSInvocation *)invocation {
    [NSException raise:NSInvalidArgumentException
                format:@"%s must override -forwardInvocation:", class_getName(object_getClass(self))];
}

- (void)doesNotRecognizeSelector:(SEL)selector {
    [NSException raise:NSInvalidArgumentException
                format:@"-[%s %s]: unrecognized selector", class_getName(object_getClass(self)),
                       sel_getName(selector)];
}

- (Class)class {
    return object_getClass(self);
}

- (Class)superclass {
    return class_getSuperclass(object_getClass(self));
}

- (id)self {
    return self;
}

- (BOOL)isEqual:(id)other {
    return self == other;
}

- (NSUInteger)hash {
    return (NSUInteger)(uintptr_t)self;
}

- (BOOL)isKindOfClass:(Class)aClass {
    for (Class c = object_getClass(self); c != Nil; c = class_getSuperclass(c)) {
        if (c == aClass) {
            return YES;
        }
    }
    return NO;
}

- (BOOL)isMemberOfClass:(Class)aClass {
    return object_getClass(self) == aClass;
}

- (BOOL)conformsToProtocol:(Protocol *)protocol {
    return class_conformsToProtocol(object_getClass(self), protocol);
}

- (BOOL)respondsToSelector:(SEL)selector {
    return class_respondsToSelector(object_getClass(self), selector);
}

- (BOOL)isProxy {
    return YES;
}

- (id)retain {
    return _objc_rootRetain(self);
}

- (oneway void)release {
    _objc_rootRelease(self);
}

- (id)autorelease {
    return _objc_rootAutorelease(self);
}

- (NSUInteger)retainCount {
    return (NSUInteger)_objc_rootRetainCount(self);
}

- (BOOL)_tryRetain {
    return _objc_rootTryRetain(self);
}

- (BOOL)_isDeallocating {
    return _objc_rootIsDeallocating(self);
}

- (BOOL)allowsWeakReference {
    return ![self _isDeallocating];
}

- (BOOL)retainWeakReference {
    return [self _tryRetain];
}

- (NSZone *)zone {
    return NULL;
}

- (NSString *)description {
    return [NSString stringWithFormat:@"<%s: %p>", class_getName(object_getClass(self)), self];
}

- (NSString *)debugDescription {
    return [self description];
}

@end

static BOOL allows(Protocol *protocol, SEL selector) {
    return protocol_getMethodDescription(protocol, selector, YES, YES).name != NULL ||
           protocol_getMethodDescription(protocol, selector, NO, YES).name != NULL;
}

@implementation NSProtocolChecker

+ (instancetype)protocolCheckerWithTarget:(NSObject *)target protocol:(Protocol *)protocol {
    return [[(NSProtocolChecker *)[self alloc] initWithTarget:target protocol:protocol] autorelease];
}

- (instancetype)initWithTarget:(NSObject *)target protocol:(Protocol *)protocol {
    _target = [target retain];
    _protocol = protocol;
    return self;
}

- (void)dealloc {
    [_target release];
    [super dealloc];
}

- (Protocol *)protocol {
    return _protocol;
}

- (NSObject *)target {
    return _target;
}

- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    struct objc_method_description method = protocol_getMethodDescription(_protocol, selector, YES, YES);

    if (method.name == NULL)
        method = protocol_getMethodDescription(_protocol, selector, NO, YES);
    // not nil, a message outside the protocol has to reach forwardInvocation: to be refused there
    if (method.types == NULL)
        return [_target methodSignatureForSelector:selector];
    return [NSMethodSignature signatureWithObjCTypes:method.types];
}

- (void)forwardInvocation:(NSInvocation *)invocation {
    if (!allows(_protocol, [invocation selector]))
        [NSException raise:NSInvalidArgumentException
                    format:@"NSProtocolChecker: %s is not in the protocol %s", sel_getName([invocation selector]), protocol_getName(_protocol)];
    [invocation invokeWithTarget:_target];
    // the target answering with itself would hand out what the checker is there to guard
    if ([[invocation methodSignature] methodReturnType][0] == '@') {
        id result = nil, checker = self;

        [invocation getReturnValue:&result];
        if (result != nil && result == _target)
            [invocation setReturnValue:&checker];
    }
}

- (BOOL)respondsToSelector:(SEL)selector {
    return allows(_protocol, selector) ? [_target respondsToSelector:selector] : (BOOL)class_respondsToSelector(object_getClass(self), selector);
}

- (BOOL)conformsToProtocol:(Protocol *)protocol {
    return protocol_conformsToProtocol(_protocol, protocol) || protocol_isEqual(_protocol, protocol);
}

@end
