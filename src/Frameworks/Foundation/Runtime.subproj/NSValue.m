/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSValue.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CFString.h>
#include <stdlib.h>
#include <string.h>

static inline id __NSAutoreleaseCF(CFTypeRef cf) {
    return cf != NULL ? (id)CFAutorelease(cf) : nil;
}

@interface NSConcreteValue : NSValue {
    void *_bytes;
    NSUInteger _size;
    char *_type;
}
@end

@implementation NSValue

+ (instancetype)allocWithZone:(NSZone *)zone {
    if (self == [NSValue class]) {
        return [NSConcreteValue allocWithZone:zone];
    }
    return [super allocWithZone:zone];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

+ (instancetype)valueWithBytes:(const void *)bytes objCType:(const char *)type {
    return [[[self alloc] initWithBytes:bytes objCType:type] autorelease];
}

+ (instancetype)value:(const void *)bytes withObjCType:(const char *)type {
    return [self valueWithBytes:bytes objCType:type];
}

- (instancetype)initWithBytes:(const void *)bytes objCType:(const char *)type {
    (void)bytes;
    (void)type;
    return [super init];
}

+ (instancetype)valueWithPointer:(const void *)pointer {
    return [self valueWithBytes:&pointer objCType:@encode(void *)];
}

+ (instancetype)valueWithNonretainedObject:(id)object {
    return [self valueWithBytes:&object objCType:@encode(id)];
}

+ (instancetype)valueWithRange:(NSRange)range {
    return [self valueWithBytes:&range objCType:@encode(NSRange)];
}

+ (instancetype)valueWithPoint:(NSPoint)point {
    return [self valueWithBytes:&point objCType:@encode(NSPoint)];
}

+ (instancetype)valueWithSize:(NSSize)size {
    return [self valueWithBytes:&size objCType:@encode(NSSize)];
}

+ (instancetype)valueWithRect:(NSRect)rect {
    return [self valueWithBytes:&rect objCType:@encode(NSRect)];
}

- (void)getValue:(void *)buffer {
    (void)buffer;
}

- (const char *)objCType {
    return "";
}

- (void *)pointerValue {
    void *pointer = NULL;
    [self getValue:&pointer];
    return pointer;
}

- (id)nonretainedObjectValue {
    id object = nil;
    [self getValue:&object];
    return object;
}

- (NSRange)rangeValue {
    NSRange range = { 0, 0 };
    [self getValue:&range];
    return range;
}

- (NSPoint)pointValue {
    NSPoint point = { 0, 0 };
    [self getValue:&point];
    return point;
}

- (NSSize)sizeValue {
    NSSize size = { 0, 0 };
    [self getValue:&size];
    return size;
}

- (NSRect)rectValue {
    NSRect rect = { { 0, 0 }, { 0, 0 } };
    [self getValue:&rect];
    return rect;
}

- (BOOL)isEqual:(id)other {
    if (self == other) {
        return YES;
    }
    if (![other isKindOfClass:[NSValue class]]) {
        return NO;
    }
    const char *t1 = [self objCType];
    const char *t2 = [(NSValue *)other objCType];
    if (t1 == NULL || t2 == NULL || strcmp(t1, t2) != 0) {
        return NO;
    }
    NSUInteger size = 0;
    NSGetSizeAndAlignment(t1, &size, NULL);
    if (size == 0) {
        return YES;
    }
    void *b1 = malloc(size);
    void *b2 = malloc(size);
    BOOL eq = NO;
    if (b1 != NULL && b2 != NULL) {
        [self getValue:b1];
        [(NSValue *)other getValue:b2];
        eq = (memcmp(b1, b2, size) == 0);
    }
    free(b1);
    free(b2);
    return eq;
}

- (NSUInteger)hash {
    const char *t = [self objCType];
    NSUInteger size = 0;
    if (t != NULL && t[0] != 0) {
        NSGetSizeAndAlignment(t, &size, NULL);
    }
    if (size == 0) {
        return 5381;
    }
    unsigned char *buf = malloc(size);
    if (buf == NULL) {
        return 5381;
    }
    [self getValue:buf];
    NSUInteger hash = 5381;
    for (NSUInteger i = 0; i < size; i++) {
        hash = ((hash << 5) + hash) ^ buf[i];
    }
    free(buf);
    return hash;
}

- (NSString *)description {
    return (NSString *)__NSAutoreleaseCF(CFStringCreateWithFormat(kCFAllocatorDefault, NULL,
                                                CFSTR("<NSValue %s>"), [self objCType]));
}

@end

@implementation NSConcreteValue

- (instancetype)initWithBytes:(const void *)bytes objCType:(const char *)type {
    self = [super init];
    if (self != nil) {
        NSUInteger size = 0;
        NSGetSizeAndAlignment(type, &size, NULL);

        _size = size;
        _bytes = size > 0 ? malloc(size) : NULL;
        if (_bytes != NULL && bytes != NULL) {
            memcpy(_bytes, bytes, size);
        }
        _type = strdup(type);
    }
    return self;
}

- (void)dealloc {
    free(_bytes);
    free(_type);
    [super dealloc];
}

- (void)getValue:(void *)buffer {
    if (_bytes != NULL && _size > 0 && buffer != NULL) {
        memcpy(buffer, _bytes, _size);
    }
}

- (const char *)objCType {
    return _type != NULL ? _type : "";
}

@end
