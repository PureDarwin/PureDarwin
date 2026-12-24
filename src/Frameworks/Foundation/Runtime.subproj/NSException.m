/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSException.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CFString.h>
#include <execinfo.h>
#include <stdlib.h>

extern CFStringRef _NSStringCreateWithFormatAndArguments(NSString *format,
                                                          va_list arguments);

NSExceptionName const NSGenericException = @"NSGenericException";
NSExceptionName const NSRangeException = @"NSRangeException";
NSExceptionName const NSInvalidArgumentException = @"NSInvalidArgumentException";
NSExceptionName const NSInternalInconsistencyException = @"NSInternalInconsistencyException";
NSExceptionName const NSMallocException = @"NSMallocException";
NSExceptionName const NSObjectNotAvailableException = @"NSObjectNotAvailableException";
NSExceptionName const NSDestinationInvalidException = @"NSDestinationInvalidException";
NSExceptionName const NSInvalidArchiveOperationException = @"NSInvalidArchiveOperationException";
NSExceptionName const NSInvalidUnarchiveOperationException = @"NSInvalidUnarchiveOperationException";

static NSUncaughtExceptionHandler *_uncaughtHandler = NULL;

NSUncaughtExceptionHandler *NSGetUncaughtExceptionHandler(void) {
    return _uncaughtHandler;
}

void NSSetUncaughtExceptionHandler(NSUncaughtExceptionHandler *handler) {
    _uncaughtHandler = handler;
}

@implementation NSException {
    NSExceptionName _name;
    NSString *_reason;
    NSDictionary *_userInfo;
    void *_returnAddresses[128];
    int _returnAddressCount;
}

+ (instancetype)exceptionWithName:(NSExceptionName)name
                           reason:(NSString *)reason
                         userInfo:(NSDictionary *)userInfo {
    return [[self alloc] initWithName:name reason:reason userInfo:userInfo];
}

+ (void)raise:(NSExceptionName)name format:(NSString *)format, ... {
    va_list args;
    va_start(args, format);
    [self raise:name format:format arguments:args];
    va_end(args);
}

+ (void)raise:(NSExceptionName)name format:(NSString *)format arguments:(va_list)args {
    NSString *reason = (NSString *)_NSStringCreateWithFormatAndArguments(
        format, args);
    [[self exceptionWithName:name reason:reason userInfo:nil] raise];
}

- (instancetype)initWithName:(NSExceptionName)name
                      reason:(NSString *)reason
                    userInfo:(NSDictionary *)userInfo {
    self = [super init];
    if (self != nil) {
        _name = name;
        _reason = reason;
        _userInfo = userInfo;
        _returnAddressCount = backtrace(_returnAddresses, 128);
    }
    return self;
}

- (void)raise {
    // PD_EXCEPTION_TRACE: every exception raised, with its reason and the frames that raised it
    if (getenv("PD_EXCEPTION_TRACE") != NULL) {
        NSLog(@"PD-EXCEPTION %@: %@\n%@", _name, _reason, [[self callStackSymbols] componentsJoinedByString:@"\n"]);
    }
    if (_uncaughtHandler != NULL) {
        _uncaughtHandler(self);
    }
    @throw self;
}

- (NSExceptionName)name {
    return _name;
}

- (NSString *)reason {
    return _reason;
}

- (NSDictionary *)userInfo {
    return _userInfo;
}

- (NSArray *)callStackReturnAddresses {
    NSMutableArray *addresses = [NSMutableArray arrayWithCapacity:(NSUInteger)_returnAddressCount];
    for (int i = 0; i < _returnAddressCount; i++) {
        [addresses addObject:[NSNumber numberWithUnsignedLongLong:(unsigned long long)(uintptr_t)_returnAddresses[i]]];
    }
    return addresses;
}

- (NSArray *)callStackSymbols {
    NSMutableArray<NSString *> *symbols = [NSMutableArray arrayWithCapacity:(NSUInteger)_returnAddressCount];
    char **names = backtrace_symbols(_returnAddresses, _returnAddressCount);
    if (names == NULL) {
        return symbols;
    }

    for (int i = 0; i < _returnAddressCount; i++) {
        CFStringRef symbol = CFStringCreateWithCString(kCFAllocatorDefault, names[i], kCFStringEncodingUTF8);

        if (symbol != NULL) {
            [symbols addObject:(NSString *)symbol];
            CFRelease(symbol);
        }
    }
    free(names);
    return symbols;
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%@: %@", _name, _reason];
}

@end

void NSAssertionFailure(const char *function, const char *file, int line,
                        NSString *format, ...) {
    va_list args;
    va_start(args, format);
    NSString *reason = (NSString *)_NSStringCreateWithFormatAndArguments(
        format, args);
    va_end(args);

    [[NSException exceptionWithName:NSInternalInconsistencyException
                             reason:[NSString stringWithFormat:@"%s (%s:%d): %@",
                                                                function, file,
                                                                line, reason]
                           userInfo:nil] raise];
}

// what a method does with a range past the end of its object, an app may catch it
__attribute__((visibility("hidden")))
void __NSCheckRange(id self, SEL cmd, NSRange range, NSUInteger length) {
    if (range.location > length || range.length > length - range.location) {
        [NSException raise:NSRangeException format:@"-[%s %s]: range {%lu, %lu} out of bounds, length %lu",
                           object_getClassName(self), sel_getName(cmd), (unsigned long)range.location,
                           (unsigned long)range.length, (unsigned long)length];
    }
}
