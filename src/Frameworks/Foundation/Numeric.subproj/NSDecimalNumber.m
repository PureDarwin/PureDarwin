/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// decimal arithmetic on a 128-bit mantissa of at most 38 digits and a power of ten from -128 to 127

#import <Foundation/NSDecimalNumber.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDictionary.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <limits.h>
#include <CoreFoundation/CFByteOrder.h>
#include <CoreFoundation/CFNumber.h>

typedef unsigned __int128 u128;

typedef struct {
    u128 m;
    int e;
    BOOL neg;
    BOOL nan;
} Dec;

NSString * const NSDecimalNumberExactnessException = @"NSDecimalNumberExactnessException";
NSString * const NSDecimalNumberOverflowException = @"NSDecimalNumberOverflowException";
NSString * const NSDecimalNumberUnderflowException = @"NSDecimalNumberUnderflowException";
NSString * const NSDecimalNumberDivideByZeroException = @"NSDecimalNumberDivideByZeroException";

#define U128_MAX (~(u128)0)

static u128 p10(int n) {
    u128 r = 1;

    while (n-- > 0)
        r *= 10;
    return r;
}

static u128 maxMantissa(void) {
    return p10(38) - 1;
}

static Dec load(const NSDecimal *d) {
    Dec x = {0, d->_exponent, d->_isNegative != 0, NO};

    if (d->_length == 0 && d->_isNegative) {
        x.nan = YES;
        x.neg = NO;
        x.e = 0;
        return x;
    }
    for (int i = d->_length - 1; i >= 0; i--)
        x.m = (x.m << 16) | d->_mantissa[i];
    return x;
}

static void store(NSDecimal *out, Dec x) {
    NSDecimal d;
    u128 m = x.m;

    memset(&d, 0, sizeof d);
    if (x.nan) {
        d._isNegative = 1;
    } else if (m != 0) {
        int n = 0;

        while (m != 0 && n < NSDecimalMaxSize) {
            d._mantissa[n++] = (unsigned short)(m & 0xffff);
            m >>= 16;
        }
        d._length = n;
        d._exponent = x.e;
        d._isNegative = x.neg;
        d._isCompact = 1;
    }
    *out = d;
}

// v divided by 10^k, rounded; sets *lost when digits were dropped
static u128 divRound(u128 v, int k, BOOL neg, NSRoundingMode mode, BOOL *lost) {
    u128 q, r, p;
    BOOL inc = NO;

    if (k <= 0)
        return v;
    if (k >= 39) {
        q = 0;
        r = v;
        if (r != 0) {
            *lost = YES;
            inc = (mode == NSRoundDown && neg) || (mode == NSRoundUp && !neg);
        }
        return inc ? 1 : 0;
    }
    p = p10(k);
    q = v / p;
    r = v % p;
    if (r == 0)
        return q;
    *lost = YES;
    switch (mode) {
    case NSRoundPlain: inc = r >= p - r; break;
    case NSRoundDown: inc = neg; break;
    case NSRoundUp: inc = !neg; break;
    case NSRoundBankers: inc = r > p - r || (r == p - r && (q & 1)); break;
    }
    return inc ? q + 1 : q;
}

static NSCalculationError finish(NSDecimal *out, u128 m, int e, BOOL neg, BOOL lost, NSRoundingMode mode) {
    Dec x = {m, e, neg, NO};

    if (m == 0) {
        x.e = 0;
        x.neg = NO;
        store(out, x);
        return lost ? NSCalculationLossOfPrecision : NSCalculationNoError;
    }
    while (x.m > maxMantissa()) {
        x.m = divRound(x.m, 1, neg, mode, &lost);
        x.e++;
    }
    while (x.m % 10 == 0 && x.e < 127) {
        x.m /= 10;
        x.e++;
    }
    if (x.e > 127) {
        x.nan = YES;
        store(out, x);
        return NSCalculationOverflow;
    }
    if (x.e < -128) {
        x.m = divRound(x.m, -128 - x.e, neg, mode, &lost);
        x.e = -128;
        if (x.m == 0) {
            x.neg = NO;
            store(out, x);
            return NSCalculationUnderflow;
        }
    }
    store(out, x);
    return lost ? NSCalculationLossOfPrecision : NSCalculationNoError;
}

void NSDecimalCopy(NSDecimal *destination, const NSDecimal *source) {
    *destination = *source;
}

void NSDecimalCompact(NSDecimal *number) {
    Dec x = load(number);

    if (!x.nan)
        finish(number, x.m, x.e, x.neg, NO, NSRoundPlain);
}

// brings both to one exponent, giving up low digits when the higher one cannot be scaled any further
static void align(Dec *a, Dec *b, BOOL *lost, NSRoundingMode mode) {
    Dec *hi = a->e >= b->e ? a : b, *lo = hi == a ? b : a;

    if (hi->m == 0) {
        hi->e = lo->e;
        return;
    }
    if (lo->m == 0) {
        lo->e = hi->e;
        return;
    }
    while (hi->e > lo->e) {
        if (hi->m <= U128_MAX / 10) {
            hi->m *= 10;
            hi->e--;
        } else {
            lo->m = divRound(lo->m, 1, lo->neg, mode, lost);
            lo->e++;
        }
    }
}

NSComparisonResult NSDecimalCompare(const NSDecimal *l, const NSDecimal *r) {
    Dec a = load(l), b = load(r);
    BOOL lost = NO;

    if (a.nan || b.nan)
        return a.nan && b.nan ? NSOrderedSame : (a.nan ? NSOrderedAscending : NSOrderedDescending);
    if (a.m == 0 && b.m == 0)
        return NSOrderedSame;
    if (a.neg != b.neg && (a.m != 0 || b.m != 0)) {
        if (a.m == 0)
            return b.neg ? NSOrderedDescending : NSOrderedAscending;
        if (b.m == 0)
            return a.neg ? NSOrderedAscending : NSOrderedDescending;
        return a.neg ? NSOrderedAscending : NSOrderedDescending;
    }
    align(&a, &b, &lost, NSRoundDown);
    if (a.m == b.m)
        return NSOrderedSame;
    return (a.m < b.m) == a.neg ? NSOrderedDescending : NSOrderedAscending;
}

void NSDecimalRound(NSDecimal *result, const NSDecimal *number, NSInteger scale, NSRoundingMode mode) {
    Dec x = load(number);
    BOOL lost = NO;

    if (x.nan || x.m == 0 || x.e >= -scale) {
        *result = *number;
        return;
    }
    x.m = divRound(x.m, (int)(-scale - x.e), x.neg, mode, &lost);
    finish(result, x.m, (int)-scale, x.neg, NO, mode);
}

NSCalculationError NSDecimalNormalize(NSDecimal *n1, NSDecimal *n2, NSRoundingMode mode) {
    Dec a = load(n1), b = load(n2);
    BOOL lost = NO;

    if (a.nan || b.nan)
        return NSCalculationNoError;
    align(&a, &b, &lost, mode);
    store(n1, a);
    store(n2, b);
    return lost ? NSCalculationLossOfPrecision : NSCalculationNoError;
}

NSCalculationError NSDecimalAdd(NSDecimal *result, const NSDecimal *l, const NSDecimal *r, NSRoundingMode mode) {
    Dec a = load(l), b = load(r);
    BOOL lost = NO, neg;
    u128 m;
    int e;

    if (a.nan || b.nan) {
        Dec n = {0, 0, NO, YES};
        store(result, n);
        return NSCalculationNoError;
    }
    align(&a, &b, &lost, mode);
    e = a.e;
    if (a.neg == b.neg) {
        neg = a.neg;
        if (__builtin_add_overflow(a.m, b.m, &m)) {
            m = a.m / 10 + b.m / 10 + (a.m % 10 + b.m % 10 + 5) / 10;
            e++;
            lost = YES;
        }
    } else if (a.m >= b.m) {
        neg = a.neg;
        m = a.m - b.m;
    } else {
        neg = b.neg;
        m = b.m - a.m;
    }
    return finish(result, m, e, neg, lost, mode);
}

NSCalculationError NSDecimalSubtract(NSDecimal *result, const NSDecimal *l, const NSDecimal *r, NSRoundingMode mode) {
    NSDecimal negated = *r;

    if (negated._length != 0)
        negated._isNegative = !negated._isNegative;
    return NSDecimalAdd(result, l, &negated, mode);
}

NSCalculationError NSDecimalMultiply(NSDecimal *result, const NSDecimal *l, const NSDecimal *r, NSRoundingMode mode) {
    Dec a = load(l), b = load(r);
    BOOL lost = NO;
    u128 m;

    if (a.nan || b.nan) {
        Dec n = {0, 0, NO, YES};
        store(result, n);
        return NSCalculationNoError;
    }
    BOOL neg = a.neg != b.neg;
    while (__builtin_mul_overflow(a.m, b.m, &m)) {
        Dec *big = a.m >= b.m ? &a : &b;

        big->m = divRound(big->m, 1, neg, mode, &lost);
        big->e++;
    }
    return finish(result, m, a.e + b.e, neg, lost, mode);
}

NSCalculationError NSDecimalDivide(NSDecimal *result, const NSDecimal *l, const NSDecimal *r, NSRoundingMode mode) {
    Dec a = load(l), b = load(r);
    BOOL lost = NO;

    if (a.nan || b.nan) {
        Dec n = {0, 0, NO, YES};
        store(result, n);
        return NSCalculationNoError;
    }
    if (b.m == 0) {
        Dec n = {0, 0, NO, YES};
        store(result, n);
        return NSCalculationDivideByZero;
    }
    BOOL neg = a.neg != b.neg;
    int e = a.e - b.e;
    u128 q = a.m / b.m, rem = a.m % b.m;

    while (rem != 0 && q <= maxMantissa() / 10 && rem <= U128_MAX / 10) {
        rem *= 10;
        q = q * 10 + rem / b.m;
        rem %= b.m;
        e--;
    }
    if (rem != 0) {
        lost = YES;
        BOOL inc = NO;

        switch (mode) {
        case NSRoundPlain: inc = rem >= b.m - rem; break;
        case NSRoundDown: inc = neg; break;
        case NSRoundUp: inc = !neg; break;
        case NSRoundBankers: inc = rem > b.m - rem || (rem == b.m - rem && (q & 1)); break;
        }
        if (inc)
            q++;
    }
    return finish(result, q, e, neg, lost, mode);
}

NSCalculationError NSDecimalPower(NSDecimal *result, const NSDecimal *number, NSUInteger power, NSRoundingMode mode) {
    NSDecimal acc, base = *number;
    NSCalculationError err = NSCalculationNoError;

    store(&acc, (Dec){1, 0, NO, NO});
    while (power != 0 && err != NSCalculationOverflow) {
        NSCalculationError step;

        if (power & 1) {
            step = NSDecimalMultiply(&acc, &acc, &base, mode);
            if (step > err) err = step;
        }
        power >>= 1;
        if (power != 0) {
            step = NSDecimalMultiply(&base, &base, &base, mode);
            if (step > err) err = step;
        }
    }
    *result = acc;
    return err;
}

NSCalculationError NSDecimalMultiplyByPowerOf10(NSDecimal *result, const NSDecimal *number, short power, NSRoundingMode mode) {
    Dec x = load(number);

    if (x.nan || x.m == 0) {
        *result = *number;
        return NSCalculationNoError;
    }
    return finish(result, x.m, x.e + power, x.neg, NO, mode);
}

NSString *NSDecimalString(const NSDecimal *dcm, id locale) {
    Dec x = load(dcm);
    char digits[64], out[400];
    int n = 0, len = 0;
    u128 m = x.m;

    if (x.nan)
        return @"NaN";
    if (m == 0)
        return @"0";
    while (m != 0) {
        digits[n++] = '0' + (int)(m % 10);
        m /= 10;
    }
    if (x.neg)
        out[len++] = '-';
    if (x.e >= 0) {
        while (n > 0)
            out[len++] = digits[--n];
        for (int i = 0; i < x.e; i++)
            out[len++] = '0';
    } else {
        int frac = -x.e;

        if (n <= frac) {
            out[len++] = '0';
            out[len++] = '.';
            for (int i = n; i < frac; i++)
                out[len++] = '0';
            while (n > 0)
                out[len++] = digits[--n];
        } else {
            int whole = n - frac;

            while (whole-- > 0)
                out[len++] = digits[--n];
            out[len++] = '.';
            while (n > 0)
                out[len++] = digits[--n];
        }
    }
    out[len] = 0;
    return [NSString stringWithUTF8String:out];
}

static Dec parse(NSString *string) {
    const char *s = [string UTF8String];
    Dec x = {0, 0, NO, NO};
    BOOL any = NO, seenPoint = NO;

    if (s == NULL) {
        x.nan = YES;
        return x;
    }
    while (*s == ' ' || *s == '\t' || *s == '\n')
        s++;
    if (*s == '-' || *s == '+')
        x.neg = *s++ == '-';
    for (; (*s >= '0' && *s <= '9') || (*s == '.' && !seenPoint); s++) {
        if (*s == '.') {
            seenPoint = YES;
            continue;
        }
        any = YES;
        if (x.m <= (maxMantissa() - 9) / 10) {
            x.m = x.m * 10 + (*s - '0');
            if (seenPoint)
                x.e--;
        } else if (!seenPoint) {
            x.e++;
        }
    }
    if (!any) {
        x.nan = YES;
        x.neg = NO;
        return x;
    }
    if (*s == 'e' || *s == 'E') {
        x.e += atoi(s + 1);
    }
    return x;
}

static double toDouble(const NSDecimal *d) {
    Dec x = load(d);
    long double v;

    if (x.nan)
        return NAN;
    v = ((long double)(unsigned long long)(x.m >> 64) * 18446744073709551616.0L + (long double)(unsigned long long)x.m) * powl(10.0L, x.e);
    return (double)(x.neg ? -v : v);
}

static long long toLongLong(const NSDecimal *d) {
    Dec x = load(d);
    u128 m = x.m;

    if (x.nan)
        return 0;
    if (x.e >= 0) {
        for (int i = 0; i < x.e && m != 0 && m <= U128_MAX / 10; i++)
            m *= 10;
    } else {
        m = x.e < -38 ? 0 : m / p10(-x.e);
    }
    if (m > (u128)LLONG_MAX)
        m = LLONG_MAX;
    return x.neg ? -(long long)m : (long long)m;
}

@implementation NSDecimalNumberHandler

static id <NSDecimalNumberBehaviors> defaultBehavior;

+ (NSDecimalNumberHandler *)defaultDecimalNumberHandler {
    static NSDecimalNumberHandler *shared;

    @synchronized (self) {
        if (shared == nil)
            shared = [[self alloc] initWithRoundingMode:NSRoundPlain scale:NSDecimalNoScale raiseOnExactness:NO raiseOnOverflow:YES raiseOnUnderflow:YES raiseOnDivideByZero:YES];
    }
    return shared;
}

+ (instancetype)decimalNumberHandlerWithRoundingMode:(NSRoundingMode)roundingMode scale:(short)scale raiseOnExactness:(BOOL)exact raiseOnOverflow:(BOOL)overflow raiseOnUnderflow:(BOOL)underflow raiseOnDivideByZero:(BOOL)divideByZero {
    return [[[self alloc] initWithRoundingMode:roundingMode scale:scale raiseOnExactness:exact raiseOnOverflow:overflow raiseOnUnderflow:underflow raiseOnDivideByZero:divideByZero] autorelease];
}

- (instancetype)initWithRoundingMode:(NSRoundingMode)roundingMode scale:(short)scale raiseOnExactness:(BOOL)exact raiseOnOverflow:(BOOL)overflow raiseOnUnderflow:(BOOL)underflow raiseOnDivideByZero:(BOOL)divideByZero {
    if ((self = [super init]) != nil) {
        _roundingMode = roundingMode;
        _scale = scale;
        _raiseOnExactness = exact;
        _raiseOnOverflow = overflow;
        _raiseOnUnderflow = underflow;
        _raiseOnDivideByZero = divideByZero;
    }
    return self;
}

- (NSRoundingMode)roundingMode {
    return _roundingMode;
}

- (short)scale {
    return _scale;
}

- (NSDecimalNumber *)exceptionDuringOperation:(SEL)operation error:(NSCalculationError)error leftOperand:(NSDecimalNumber *)left rightOperand:(NSDecimalNumber *)right {
    NSString *name = nil;

    switch (error) {
    case NSCalculationLossOfPrecision: name = _raiseOnExactness ? NSDecimalNumberExactnessException : nil; break;
    case NSCalculationOverflow: name = _raiseOnOverflow ? NSDecimalNumberOverflowException : nil; break;
    case NSCalculationUnderflow: name = _raiseOnUnderflow ? NSDecimalNumberUnderflowException : nil; break;
    case NSCalculationDivideByZero: name = _raiseOnDivideByZero ? NSDecimalNumberDivideByZeroException : nil; break;
    default: break;
    }
    if (name != nil)
        [NSException raise:name format:@"%s", sel_getName(operation)];
    return nil;
}

@end

@implementation NSDecimalNumber

+ (id <NSDecimalNumberBehaviors>)defaultBehavior {
    return defaultBehavior != nil ? defaultBehavior : [NSDecimalNumberHandler defaultDecimalNumberHandler];
}

+ (void)setDefaultBehavior:(id <NSDecimalNumberBehaviors>)behavior {
    [behavior retain];
    [defaultBehavior release];
    defaultBehavior = behavior;
}

+ (NSDecimalNumber *)decimalNumberWithMantissa:(unsigned long long)mantissa exponent:(short)exponent isNegative:(BOOL)flag {
    return [[[self alloc] initWithMantissa:mantissa exponent:exponent isNegative:flag] autorelease];
}

+ (NSDecimalNumber *)decimalNumberWithDecimal:(NSDecimal)dcm {
    return [[[self alloc] initWithDecimal:dcm] autorelease];
}

+ (NSDecimalNumber *)decimalNumberWithString:(NSString *)s {
    return [[[self alloc] initWithString:s] autorelease];
}

+ (NSDecimalNumber *)decimalNumberWithString:(NSString *)s locale:(id)locale {
    return [[[self alloc] initWithString:s locale:locale] autorelease];
}

+ (NSDecimalNumber *)zero {
    return [self decimalNumberWithMantissa:0 exponent:0 isNegative:NO];
}

+ (NSDecimalNumber *)one {
    return [self decimalNumberWithMantissa:1 exponent:0 isNegative:NO];
}

+ (NSDecimalNumber *)minimumDecimalNumber {
    Dec x = {maxMantissa(), 127, YES, NO};
    NSDecimal d;

    store(&d, x);
    return [self decimalNumberWithDecimal:d];
}

+ (NSDecimalNumber *)maximumDecimalNumber {
    Dec x = {maxMantissa(), 127, NO, NO};
    NSDecimal d;

    store(&d, x);
    return [self decimalNumberWithDecimal:d];
}

+ (NSDecimalNumber *)notANumber {
    Dec x = {0, 0, NO, YES};
    NSDecimal d;

    store(&d, x);
    return [self decimalNumberWithDecimal:d];
}

- (instancetype)initWithMantissa:(unsigned long long)mantissa exponent:(short)exponent isNegative:(BOOL)flag {
    if ((self = [super init]) != nil)
        finish(&_decimal, mantissa, exponent, flag, NO, NSRoundPlain);
    return self;
}

- (instancetype)initWithDecimal:(NSDecimal)dcm {
    if ((self = [super init]) != nil)
        _decimal = dcm;
    return self;
}

- (instancetype)initWithString:(NSString *)s {
    return [self initWithString:s locale:nil];
}

- (instancetype)initWithString:(NSString *)s locale:(id)locale {
    if ((self = [super init]) != nil) {
        Dec x = parse(s);

        if (x.nan)
            store(&_decimal, x);
        else
            finish(&_decimal, x.m, x.e, x.neg, NO, NSRoundPlain);
    }
    return self;
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

// the keys that the number formatters of AppKit's own nibs use
- (void)encodeWithCoder:(NSCoder *)coder {
    [coder encodeInt:_decimal._exponent forKey:@"NS.exponent"];
    [coder encodeInt:_decimal._length forKey:@"NS.length"];
    [coder encodeBool:_decimal._isNegative forKey:@"NS.negative"];
    [coder encodeBool:_decimal._isCompact forKey:@"NS.compact"];
    [coder encodeInt:(int)CFByteOrderGetCurrent() forKey:@"NS.mantissa.bo"];
    [coder encodeBytes:(const uint8_t *)_decimal._mantissa length:sizeof(_decimal._mantissa) forKey:@"NS.mantissa"];
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    NSUInteger length = 0;
    const uint8_t *bytes = [coder decodeBytesForKey:@"NS.mantissa" returnedLength:&length];
    BOOL swap = [coder decodeIntForKey:@"NS.mantissa.bo"] != (int)CFByteOrderGetCurrent();
    int digits = [coder decodeIntForKey:@"NS.length"];

    if ((self = [super init]) == nil)
        return nil;
    memset(&_decimal, 0, sizeof(_decimal));
    _decimal._exponent = [coder decodeIntForKey:@"NS.exponent"];
    _decimal._isNegative = [coder decodeBoolForKey:@"NS.negative"];
    _decimal._isCompact = [coder decodeBoolForKey:@"NS.compact"];
    if (bytes != NULL && digits > 0 && digits <= NSDecimalMaxSize && length >= digits * sizeof(uint16_t)) {
        memcpy(_decimal._mantissa, bytes, digits * sizeof(uint16_t));
        for (int i = 0; i < digits && swap; i++)
            _decimal._mantissa[i] = CFSwapInt16(_decimal._mantissa[i]);
        _decimal._length = digits;
    }
    return self;
}

- (NSDecimal)decimalValue {
    return _decimal;
}

- (NSString *)descriptionWithLocale:(id)locale {
    return NSDecimalString(&_decimal, locale);
}

- (NSString *)description {
    return NSDecimalString(&_decimal, nil);
}

- (NSString *)stringValue {
    return [self description];
}

// NSNumber forwards these to CF, but this is an ordinary object
- (id)retain {
    return ((id (*)(id, SEL))[NSObject instanceMethodForSelector:@selector(retain)])(self, _cmd);
}

- (oneway void)release {
    ((void (*)(id, SEL))[NSObject instanceMethodForSelector:@selector(release)])(self, _cmd);
}

- (NSUInteger)retainCount {
    return ((NSUInteger (*)(id, SEL))[NSObject instanceMethodForSelector:@selector(retainCount)])(self, _cmd);
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

- (CFTypeID)_cfTypeID {
    return CFNumberGetTypeID();
}

- (CFNumberType)_cfNumberType {
    return kCFNumberDoubleType;
}

- (Boolean)_getValue:(void *)value forType:(CFNumberType)type {
    if (type == kCFNumberDoubleType || type == kCFNumberFloat64Type)
        *(double *)value = toDouble(&_decimal);
    else if (type == kCFNumberLongLongType || type == kCFNumberSInt64Type)
        *(long long *)value = toLongLong(&_decimal);
    else
        return false;
    return true;
}

- (const char *)objCType {
    return "d";
}

- (double)doubleValue { return toDouble(&_decimal); }
- (float)floatValue { return (float)toDouble(&_decimal); }
- (long long)longLongValue { return toLongLong(&_decimal); }
- (unsigned long long)unsignedLongLongValue { return (unsigned long long)toLongLong(&_decimal); }
- (long)longValue { return (long)toLongLong(&_decimal); }
- (unsigned long)unsignedLongValue { return (unsigned long)toLongLong(&_decimal); }
- (int)intValue { return (int)toLongLong(&_decimal); }
- (unsigned int)unsignedIntValue { return (unsigned int)toLongLong(&_decimal); }
- (short)shortValue { return (short)toLongLong(&_decimal); }
- (unsigned short)unsignedShortValue { return (unsigned short)toLongLong(&_decimal); }
- (char)charValue { return (char)toLongLong(&_decimal); }
- (unsigned char)unsignedCharValue { return (unsigned char)toLongLong(&_decimal); }
- (NSInteger)integerValue { return (NSInteger)toLongLong(&_decimal); }
- (NSUInteger)unsignedIntegerValue { return (NSUInteger)toLongLong(&_decimal); }
- (BOOL)boolValue { return _decimal._length != 0; }

- (NSComparisonResult)compare:(NSNumber *)other {
    NSDecimal o = [other decimalValue];

    if (other == nil)
        [NSException raise:NSInvalidArgumentException format:@"-[NSDecimalNumber compare:] nil argument"];
    return NSDecimalCompare(&_decimal, &o);
}

- (BOOL)isEqualToNumber:(NSNumber *)other {
    return [self isEqual:other];
}

- (BOOL)isEqual:(id)other {
    if (self == other)
        return YES;
    if (![other isKindOfClass:[NSNumber class]])
        return NO;
    return [self compare:other] == NSOrderedSame;
}

- (NSUInteger)hash {
    NSDecimal d = _decimal;

    NSDecimalCompact(&d);
    return (NSUInteger)[NSDecimalString(&d, nil) hash];
}

typedef NSCalculationError (*BinaryOp)(NSDecimal *, const NSDecimal *, const NSDecimal *, NSRoundingMode);

- (NSDecimalNumber *)apply:(BinaryOp)op sel:(SEL)sel to:(NSDecimalNumber *)other behavior:(id <NSDecimalNumberBehaviors>)behavior {
    NSDecimal a = _decimal, b = [other decimalValue], r;
    NSCalculationError err = op(&r, &a, &b, [behavior roundingMode]);
    NSDecimalNumber *result;

    if (err != NSCalculationNoError) {
        result = [behavior exceptionDuringOperation:sel error:err leftOperand:self rightOperand:other];
        if (result != nil)
            return result;
    }
    if ([behavior scale] != NSDecimalNoScale)
        NSDecimalRound(&r, &r, [behavior scale], [behavior roundingMode]);
    return [NSDecimalNumber decimalNumberWithDecimal:r];
}

- (NSDecimalNumber *)decimalNumberByAdding:(NSDecimalNumber *)n {
    return [self decimalNumberByAdding:n withBehavior:[NSDecimalNumber defaultBehavior]];
}

- (NSDecimalNumber *)decimalNumberByAdding:(NSDecimalNumber *)n withBehavior:(id <NSDecimalNumberBehaviors>)b {
    return [self apply:NSDecimalAdd sel:_cmd to:n behavior:b];
}

- (NSDecimalNumber *)decimalNumberBySubtracting:(NSDecimalNumber *)n {
    return [self decimalNumberBySubtracting:n withBehavior:[NSDecimalNumber defaultBehavior]];
}

- (NSDecimalNumber *)decimalNumberBySubtracting:(NSDecimalNumber *)n withBehavior:(id <NSDecimalNumberBehaviors>)b {
    return [self apply:NSDecimalSubtract sel:_cmd to:n behavior:b];
}

- (NSDecimalNumber *)decimalNumberByMultiplyingBy:(NSDecimalNumber *)n {
    return [self decimalNumberByMultiplyingBy:n withBehavior:[NSDecimalNumber defaultBehavior]];
}

- (NSDecimalNumber *)decimalNumberByMultiplyingBy:(NSDecimalNumber *)n withBehavior:(id <NSDecimalNumberBehaviors>)b {
    return [self apply:NSDecimalMultiply sel:_cmd to:n behavior:b];
}

- (NSDecimalNumber *)decimalNumberByDividingBy:(NSDecimalNumber *)n {
    return [self decimalNumberByDividingBy:n withBehavior:[NSDecimalNumber defaultBehavior]];
}

- (NSDecimalNumber *)decimalNumberByDividingBy:(NSDecimalNumber *)n withBehavior:(id <NSDecimalNumberBehaviors>)b {
    return [self apply:NSDecimalDivide sel:_cmd to:n behavior:b];
}

- (NSDecimalNumber *)decimalNumberByRaisingToPower:(NSUInteger)power {
    return [self decimalNumberByRaisingToPower:power withBehavior:[NSDecimalNumber defaultBehavior]];
}

- (NSDecimalNumber *)decimalNumberByRaisingToPower:(NSUInteger)power withBehavior:(id <NSDecimalNumberBehaviors>)b {
    NSDecimal r;
    NSCalculationError err = NSDecimalPower(&r, &_decimal, power, [b roundingMode]);
    NSDecimalNumber *result;

    if (err != NSCalculationNoError && (result = [b exceptionDuringOperation:_cmd error:err leftOperand:self rightOperand:nil]) != nil)
        return result;
    if ([b scale] != NSDecimalNoScale)
        NSDecimalRound(&r, &r, [b scale], [b roundingMode]);
    return [NSDecimalNumber decimalNumberWithDecimal:r];
}

- (NSDecimalNumber *)decimalNumberByMultiplyingByPowerOf10:(short)power {
    return [self decimalNumberByMultiplyingByPowerOf10:power withBehavior:[NSDecimalNumber defaultBehavior]];
}

- (NSDecimalNumber *)decimalNumberByMultiplyingByPowerOf10:(short)power withBehavior:(id <NSDecimalNumberBehaviors>)b {
    NSDecimal r;
    NSCalculationError err = NSDecimalMultiplyByPowerOf10(&r, &_decimal, power, [b roundingMode]);
    NSDecimalNumber *result;

    if (err != NSCalculationNoError && (result = [b exceptionDuringOperation:_cmd error:err leftOperand:self rightOperand:nil]) != nil)
        return result;
    return [NSDecimalNumber decimalNumberWithDecimal:r];
}

- (NSDecimalNumber *)decimalNumberByRoundingAccordingToBehavior:(id <NSDecimalNumberBehaviors>)b {
    NSDecimal r;

    if ([b scale] == NSDecimalNoScale)
        return self;
    NSDecimalRound(&r, &_decimal, [b scale], [b roundingMode]);
    return [NSDecimalNumber decimalNumberWithDecimal:r];
}

@end

@implementation NSNumber (NSDecimalNumberExtension)

- (NSDecimal)decimalValue {
    NSDecimal d;
    const char *type = [self objCType];
    Dec x;

    if (type[0] == 'f' || type[0] == 'd')
        x = parse([NSString stringWithFormat:@"%.15g", [self doubleValue]]);
    else if ([self longLongValue] < 0)
        x = (Dec){(u128)(-(long long)[self longLongValue]), 0, YES, NO};
    else
        x = (Dec){(u128)[self longLongValue], 0, NO, NO};
    finish(&d, x.m, x.e, x.neg, NO, NSRoundPlain);
    return d;
}

@end
