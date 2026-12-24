// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// invocation_test.m - each call must give the same through NSInvocation and both kinds of forwarding as sent directly
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x, y; } Pair;
typedef struct { double x, y, w, h; } Quad;
typedef struct { long at, length; } Longs;
typedef struct { double d; long l; } FloatFirst;
typedef struct { long l; double d; } IntFirst;
typedef struct { float a, b, c; } Floats3;
typedef struct { float a[4]; } FloatArray;
typedef struct { unsigned char c[3]; } Bytes3;
typedef struct { int a[6]; } Ints6;
typedef struct { float f; int i; } SharedWord;
typedef struct { Pair p; } Nested;
typedef union { double d; long l; } Either;
typedef struct { Either e; int tag; } Tagged;
typedef struct { id object; BOOL flag; } Holder;
typedef struct { long double v; } Wide;
typedef struct { char c; short s; int i; } Small;

@protocol Calls
- (Pair)pair:(Pair)p by:(double)k;
- (Quad)quad:(Quad)q by:(int)k;
- (Longs)longs:(Longs)v by:(long)k;
- (FloatFirst)floatFirst:(FloatFirst)v by:(long)k;
- (IntFirst)intFirst:(IntFirst)v by:(double)k;
- (Floats3)floats3:(Floats3)v by:(float)k;
- (FloatArray)floatArray:(FloatArray)v by:(float)k;
- (Bytes3)bytes3:(Bytes3)v by:(char)k;
- (Ints6)ints6:(Ints6)v by:(int)k;
- (SharedWord)sharedWord:(SharedWord)v by:(int)k;
- (Nested)nested:(Nested)v by:(double)k;
- (Tagged)tagged:(Tagged)v by:(int)k;
- (Holder)holder:(Holder)v;
- (Wide)wide:(Wide)v by:(long double)k;
- (long double)longDouble:(int)a and:(long double)v and:(int)b;
- (Small)small:(Small)v;
- (long)a:(long)a b:(long)b c:(long)c spilled:(Longs)s after:(long)e after:(char)f after:(short)g;
- (double)a:(Pair)a b:(Pair)b c:(Pair)c d:(float)d spilled:(Pair)s after:(float)e after:(float)f after:(int)g after:(double)h;
- (long)mixed:(int)a quad:(Quad)q longs:(Longs)l floatFirst:(FloatFirst)f ints:(Ints6)i last:(int)z;
- (int)call:(int (^)(int))block with:(int)n;
- (float)half:(float)v;
- (BOOL)isOdd:(int)v;
- (void)raise;
- (Quad)raiseQuad;
- (Pair)raisePair:(Quad)q;
@end

@interface Real : NSObject <Calls>
@end
@implementation Real
- (Pair)pair:(Pair)p by:(double)k { return (Pair){ p.x * k, p.y - k }; }
- (Quad)quad:(Quad)q by:(int)k { return (Quad){ q.x + k, q.y + 2 * k, q.w + 3 * k, q.h + 4 * k }; }
- (Longs)longs:(Longs)v by:(long)k { return (Longs){ v.at * k, v.length + k }; }
- (FloatFirst)floatFirst:(FloatFirst)v by:(long)k { return (FloatFirst){ v.d + k, v.l - k }; }
- (IntFirst)intFirst:(IntFirst)v by:(double)k { return (IntFirst){ v.l + 1, v.d * k }; }
- (Floats3)floats3:(Floats3)v by:(float)k { return (Floats3){ v.a * k, v.b * k, v.c * k }; }
- (FloatArray)floatArray:(FloatArray)v by:(float)k { return (FloatArray){ { v.a[0] + k, v.a[1] + k, v.a[2] + k, v.a[3] + k } }; }
- (Bytes3)bytes3:(Bytes3)v by:(char)k { return (Bytes3){ { v.c[0] + k, v.c[1] + k, v.c[2] + k } }; }
- (Ints6)ints6:(Ints6)v by:(int)k { for (int i = 0; i < 6; i++) v.a[i] *= k; return v; }
- (SharedWord)sharedWord:(SharedWord)v by:(int)k { return (SharedWord){ v.f + k, v.i + k }; }
- (Nested)nested:(Nested)v by:(double)k { return (Nested){ { v.p.y * k, v.p.x * k } }; }
- (Tagged)tagged:(Tagged)v by:(int)k { v.e.l += k; v.tag -= k; return v; }
- (Holder)holder:(Holder)v { return (Holder){ v.object, !v.flag }; }
- (Wide)wide:(Wide)v by:(long double)k { return (Wide){ v.v * k }; }
- (long double)longDouble:(int)a and:(long double)v and:(int)b { return a * v + b; }
- (Small)small:(Small)v { return (Small){ v.c + 1, v.s + 1, v.i + 1 }; }
- (long)a:(long)a b:(long)b c:(long)c spilled:(Longs)s after:(long)e after:(char)f after:(short)g {
    return a + 10 * b + 100 * c + 1000 * s.at + 10000 * s.length + 100000 * e + 1000000 * f + 10000000L * g;
}
- (double)a:(Pair)a b:(Pair)b c:(Pair)c d:(float)d spilled:(Pair)s after:(float)e after:(float)f after:(int)g after:(double)h {
    return a.x + 2 * a.y + 4 * b.x + 8 * b.y + 16 * c.x + 32 * c.y + 64 * d + 128 * s.x + 256 * s.y + 512 * e + 1024 * f + 2048 * g + 4096 * h;
}
- (long)mixed:(int)a quad:(Quad)q longs:(Longs)l floatFirst:(FloatFirst)f ints:(Ints6)i last:(int)z {
    return a + (long)(q.x + q.y + q.w + q.h) + 100 * l.at + 1000 * l.length + 10000 * (long)f.d + 100000 * f.l + 1000000 * i.a[5] + 10000000L * z;
}
- (int)call:(int (^)(int))block with:(int)n { return block(n); }
- (float)half:(float)v { return v / 2; }
- (BOOL)isOdd:(int)v { return v & 1; }
- (void)raise { [NSException raise:@"Thrown" format:@"void"]; }
- (Quad)raiseQuad { [NSException raise:@"Thrown" format:@"quad"]; return (Quad){ 0 }; }
- (Pair)raisePair:(Quad)q { [NSException raise:@"Thrown" format:@"pair %g", q.h]; return (Pair){ 0 }; }
@end

// forwards the slow way, the target may be another one of these
@interface Slow : NSProxy {
@public
    id target;
}
@end
@implementation Slow
- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector { return [target methodSignatureForSelector:selector]; }
- (void)forwardInvocation:(NSInvocation *)invocation { [invocation invokeWithTarget:target]; }
@end

@interface Fast : NSObject {
@public
    id target;
}
@end
@implementation Fast
- (id)forwardingTargetForSelector:(SEL)selector { return target; }
@end

@interface Thrower : NSObject
@end
@implementation Thrower
- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector { return [NSMethodSignature signatureWithObjCTypes:"{Quad=dddd}@:"]; }
- (void)forwardInvocation:(NSInvocation *)invocation { [NSException raise:@"Thrown" format:@"forward"]; }
@end

static int passed, failed;
static const char *only;
static void check(const char *route, const char *name, BOOL (^body)(void)) {
    const char *why = "";
    BOOL ok = NO;

    if (only != NULL && strcmp(only, name) != 0)
        return;
    printf("RUN %s %s\n", route, name);
    fflush(stdout);
    @autoreleasepool {
        @try {
            ok = body();
        } @catch (NSException *e) {
            why = strdup([[e reason] UTF8String]);
        }
    }
    printf("%s %s %s %s\n", ok ? "PASS" : "FAIL", route, name, why);
    fflush(stdout);
    *(ok ? &passed : &failed) += 1;
}
#define C(name, ...) check(route, name, ^BOOL { __VA_ARGS__; })

static BOOL thrown(NSString *reason, void (^body)(void)) {
    BOOL cleaned = NO;

    @try {
        @try {
            body();
        } @finally {
            cleaned = YES;
        }
    } @catch (NSException *e) {
        return cleaned && [[e name] isEqual:@"Thrown"] && [[e reason] isEqual:reason];
    }
    return NO;
}

static void calls(const char *route, id<Calls> o) {
    C("pair", Pair r = [o pair:(Pair){ 1.5, 2.5 } by:2]; return r.x == 3 && r.y == 0.5);
    C("quad", Quad r = [o quad:(Quad){ 1, 2, 3, 4 } by:10]; return r.x == 11 && r.y == 22 && r.w == 33 && r.h == 44);
    C("longs", Longs r = [o longs:(Longs){ 7, 8 } by:3]; return r.at == 21 && r.length == 11);
    C("floatFirst", FloatFirst r = [o floatFirst:(FloatFirst){ 1.25, 9 } by:4]; return r.d == 5.25 && r.l == 5);
    C("intFirst", IntFirst r = [o intFirst:(IntFirst){ 9, 1.25 } by:4]; return r.l == 10 && r.d == 5);
    C("floats3", Floats3 r = [o floats3:(Floats3){ 1, 2, 3 } by:2]; return r.a == 2 && r.b == 4 && r.c == 6);
    C("floatArray", FloatArray r = [o floatArray:(FloatArray){ { 1, 2, 3, 4 } } by:1]; return r.a[0] == 2 && r.a[1] == 3 && r.a[2] == 4 && r.a[3] == 5);
    C("bytes3", Bytes3 r = [o bytes3:(Bytes3){ { 1, 2, 3 } } by:5]; return r.c[0] == 6 && r.c[1] == 7 && r.c[2] == 8);
    C("ints6", Ints6 r = [o ints6:(Ints6){ { 1, 2, 3, 4, 5, 6 } } by:3]; return r.a[0] == 3 && r.a[3] == 12 && r.a[5] == 18);
    C("sharedWord", SharedWord r = [o sharedWord:(SharedWord){ 1.5, 7 } by:2]; return r.f == 3.5 && r.i == 9);
    C("nested", Nested r = [o nested:(Nested){ { 3, 4 } } by:2]; return r.p.x == 8 && r.p.y == 6);
    C("tagged", Tagged v = { .tag = 5 }; v.e.l = 1L << 40; Tagged r = [o tagged:v by:3]; return r.e.l == (1L << 40) + 3 && r.tag == 2);
    C("holder", Holder r = [o holder:(Holder){ @"x", NO }]; return r.object == @"x" && r.flag == YES);
    C("wide", Wide r = [o wide:(Wide){ 1.25L } by:4]; return r.v == 5);
    C("longDouble", return [o longDouble:3 and:1.5L and:7] == 11.5L);
    C("small", Small r = [o small:(Small){ 1, 2, 3 }]; return r.c == 2 && r.s == 3 && r.i == 4);
    C("spilled struct", return [o a:1 b:2 c:3 spilled:(Longs){ 4, 5 } after:6 after:7 after:8] == 87654321);
    C("spilled floats", return [o a:(Pair){ 1, 1 } b:(Pair){ 1, 1 } c:(Pair){ 1, 1 } d:1 spilled:(Pair){ 1, 1 } after:1 after:1 after:1 after:1] == 8191);
    C("mixed", return [o mixed:1 quad:(Quad){ 1, 2, 3, 4 } longs:(Longs){ 2, 3 } floatFirst:(FloatFirst){ 4, 5 } ints:(Ints6){ { 0, 0, 0, 0, 0, 6 } } last:7] == 76543211);
    C("block", return [o call:^(int n) { return n * 3; } with:5] == 15);
    C("float", return [o half:5] == 2.5f);
    C("bool", return [o isOdd:3] == YES && [o isOdd:4] == NO);
    C("raise", return thrown(@"void", ^{ [o raise]; }));
    C("raise large", return thrown(@"quad", ^{ [o raiseQuad]; }));
    C("raise small", return thrown(@"pair 4", ^{ [o raisePair:(Quad){ 1, 2, 3, 4 }]; }));
}

static NSInvocation *invocation(id target, SEL selector) {
    NSInvocation *i = [NSInvocation invocationWithMethodSignature:[target methodSignatureForSelector:selector]];

    [i setTarget:target];
    [i setSelector:selector];
    return i;
}

static void invocations(id real) {
    const char *route = "invocation";

    C("array in a struct", FloatArray v = { { 1, 2, 3, 4 } }, r, back; float k = 1;
        NSInvocation *i = invocation(real, @selector(floatArray:by:));
        [i setArgument:&v atIndex:2]; [i setArgument:&k atIndex:3]; [i invoke]; [i getReturnValue:&r]; [i getArgument:&back atIndex:2];
        return r.a[0] == 2 && r.a[3] == 5 && memcmp(&v, &back, sizeof(v)) == 0);
    C("large array in a struct", Ints6 v = { { 1, 2, 3, 4, 5, 6 } }, r; int k = 2;
        NSInvocation *i = invocation(real, @selector(ints6:by:));
        [i setArgument:&v atIndex:2]; [i setArgument:&k atIndex:3]; [i invoke]; [i getReturnValue:&r];
        return r.a[0] == 2 && r.a[5] == 12);
    C("raise", return thrown(@"void", ^{ [invocation(real, @selector(raise)) invoke]; }));
    C("raise large", return thrown(@"quad", ^{ [invocation(real, @selector(raiseQuad)) invoke]; }));
    C("raise in forwardInvocation", return thrown(@"forward", ^{ [(id<Calls>)[[Thrower new] autorelease] raiseQuad]; }));
    C("unrecognized", @try { [(id<Calls>)[NSNull null] raiseQuad]; } @catch (NSException *e) { return [[e name] isEqual:NSInvalidArgumentException]; } return NO);
    C("block signature", NSMethodSignature *s = [real methodSignatureForSelector:@selector(call:with:)];
        return [s numberOfArguments] == 4 && strncmp([s getArgumentTypeAtIndex:2], "@?", 2) == 0 && strcmp([s getArgumentTypeAtIndex:3], "i") == 0);
    C("signature with names", NSMethodSignature *s = [NSMethodSignature signatureWithObjCTypes:"v@:@\"NSString\"@?<v@?q>{P=\"x\"d\"y\"d}i"];
        return [s numberOfArguments] == 6 && strcmp([s getArgumentTypeAtIndex:5], "i") == 0);
}

static void sizes(void) {
    const char *route = "sizes";

    C("name with brackets", NSUInteger n = 0; NSGetSizeAndAlignment("{(anonymous namespace)::P=dd}", &n, NULL); return n == 16);
    C("block with a signature", NSUInteger n = 0; const char *end = NSGetSizeAndAlignment("@?<v@?q>i", &n, NULL); return n == sizeof(id) && *end == 'i');
}

int main(int argc, char **argv) {
    @autoreleasepool {
        Real *real = [Real new];
        Slow *slow = [Slow alloc], *twice = [Slow alloc];
        Fast *fast = [Fast new];

        only = argc > 1 ? argv[1] : NULL;
        slow->target = real;
        fast->target = real;
        twice->target = slow;
        calls("direct", real);
        calls("forwardInvocation", (id)slow);
        calls("forwardingTarget", (id)fast);
        calls("two proxies", (id)twice);
        invocations(real);
        sizes();
        printf("DONE %d passed, %d failed\n", passed, failed);
    }
    return failed != 0;
}
