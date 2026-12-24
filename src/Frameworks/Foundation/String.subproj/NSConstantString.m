// NSConstantString.m - the class behind @"..." literals under libobjc2, for Argon on Linux
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// on PureDarwin clang emits CFString constants and this file is empty

#import <Foundation/NSString.h>

#if ARGON_LIBOBJC2 && defined(__OBJC_GNUSTEP_RUNTIME_ABI__) && __OBJC_GNUSTEP_RUNTIME_ABI__ < 20
#include <string.h>

// clang's gnustep-1 literal, as the wasm build uses: NUL-terminated UTF-8 and its length in bytes
@interface NSConstantString : NSString {
    const char *_data;
    unsigned int _bytes;
}
@end

@implementation NSConstantString

// ASCII literals index directly, anything else goes through a decoded copy
- (BOOL)_isASCII
{
    for (unsigned int i = 0; i < _bytes; i++)
        if ((unsigned char)_data[i] >= 0x80)
            return NO;
    return YES;
}

- (NSString *)_decoded
{
    return [NSString stringWithUTF8String:_data];
}

- (NSUInteger)length
{
    return [self _isASCII] ? _bytes : [[self _decoded] length];
}

- (unichar)characterAtIndex:(NSUInteger)index
{
    __NSCheckRange(self, _cmd, NSMakeRange(index, 1), [self length]);
    return [self _isASCII] ? (unichar)(unsigned char)_data[index] : [[self _decoded] characterAtIndex:index];
}

- (void)getCharacters:(unichar *)buffer range:(NSRange)range
{
    __NSCheckRange(self, _cmd, range, [self length]);
    if (![self _isASCII]) {
        [[self _decoded] getCharacters:buffer range:range];
        return;
    }
    for (NSUInteger i = 0; i < range.length; i++)
        buffer[i] = (unsigned char)_data[range.location + i];
}

- (const char *)UTF8String
{
    return _data;
}

// literals live in the binary for the life of the process
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return (NSUInteger)-1; }
- (id)copyWithZone:(NSZone *)zone { return self; }

@end

#elif ARGON_LIBOBJC2
#include <string.h>

extern void __NSCheckRange(id self, SEL cmd, NSRange range, NSUInteger length) __attribute__((visibility("hidden")));

// clang's gnustep-2 literal: flags give the encoding, length counts UTF-16 units, size counts bytes
enum { NSConstantStringASCII = 0, NSConstantStringUTF8 = 1, NSConstantStringUTF16 = 2 };

@interface NSConstantString : NSString {
    uint32_t _flags;
    uint32_t _length;
    uint32_t _size;
    uint32_t _hash;
    const char *_data;
}
@end

@implementation NSConstantString

- (BOOL)_isUTF16
{
    return (_flags & 3) == NSConstantStringUTF16;
}

- (NSUInteger)length
{
    return _length;
}

- (unichar)characterAtIndex:(NSUInteger)index
{
    __NSCheckRange(self, _cmd, NSMakeRange(index, 1), [self length]);
    if ([self _isUTF16])
        return ((const unichar *)_data)[index];
    if ((_flags & 3) == NSConstantStringASCII)
        return (unsigned char)_data[index];
    return [[NSString stringWithUTF8String:_data] characterAtIndex:index];
}

- (void)getCharacters:(unichar *)buffer range:(NSRange)range
{
    __NSCheckRange(self, _cmd, range, [self length]);
    if ([self _isUTF16]) {
        memcpy(buffer, (const unichar *)_data + range.location, range.length * sizeof(unichar));
        return;
    }
    if ((_flags & 3) == NSConstantStringASCII) {
        for (NSUInteger i = 0; i < range.length; i++)
            buffer[i] = (unsigned char)_data[range.location + i];
        return;
    }
    [[NSString stringWithUTF8String:_data] getCharacters:buffer range:range];
}

// ASCII and UTF-8 literals are already NUL-terminated UTF-8
- (const char *)UTF8String
{
    if (![self _isUTF16])
        return _data;
    return [super UTF8String];
}

// literals live in the binary for the life of the process
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return (NSUInteger)-1; }
- (id)copyWithZone:(NSZone *)zone { return self; }

@end

// clang packs ASCII literals shorter than 9 characters into the pointer: tag 4 in bits 0-2,
// the length in bits 3-6, then 7 bits per character from bit 57 down
BOOL objc_registerSmallObjectClass_np(Class cls, uintptr_t mask);

@interface NSTinyString : NSString
@end

@implementation NSTinyString

+ (void)load
{
    objc_registerSmallObjectClass_np(self, 4);
}

static inline uintptr_t tinyBits(id string)
{
    return (uintptr_t)string;
}

- (NSUInteger)length
{
    return (tinyBits(self) >> 3) & 0xf;
}

- (unichar)characterAtIndex:(NSUInteger)index
{
    __NSCheckRange(self, _cmd, NSMakeRange(index, 1), [self length]);
    return (unichar)((tinyBits(self) >> (57 - index * 7)) & 0x7f);
}

- (void)getCharacters:(unichar *)buffer range:(NSRange)range
{
    __NSCheckRange(self, _cmd, range, [self length]);
    for (NSUInteger i = 0; i < range.length; i++)
        buffer[i] = [self characterAtIndex:range.location + i];
}

// tagged pointers are not objects in memory, retaining one is a no-op
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return (NSUInteger)-1; }
- (id)copyWithZone:(NSZone *)zone { return self; }

@end
#endif
