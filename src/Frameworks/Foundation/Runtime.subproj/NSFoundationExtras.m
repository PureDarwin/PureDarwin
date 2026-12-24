// NSFoundationExtras.m - NSIndexPath, relative date text and background activity timers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSFoundationExtras.h>
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

@implementation NSIndexPath

+ (instancetype)indexPathWithIndex:(NSUInteger)index { return [[[self alloc] initWithIndex:index] autorelease]; }

+ (instancetype)indexPathWithIndexes:(const NSUInteger *)indexes length:(NSUInteger)length
{
    return [[[self alloc] initWithIndexes:indexes length:length] autorelease];
}

- (instancetype)initWithIndex:(NSUInteger)index { return [self initWithIndexes:&index length:1]; }

- (instancetype)initWithIndexes:(const NSUInteger *)indexes length:(NSUInteger)length
{
    if ((self = [super init])) {
        _length = length;
        _indexes = malloc(sizeof(NSUInteger) * (length ? length : 1));
        if (length)
            memcpy(_indexes, indexes, sizeof(NSUInteger) * length);
    }
    return self;
}

- (void)dealloc { free(_indexes); [super dealloc]; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSUInteger)length { return _length; }

- (NSIndexPath *)indexPathByAddingIndex:(NSUInteger)index
{
    NSUInteger *n = malloc(sizeof(NSUInteger) * (_length + 1));
    NSIndexPath *p;

    memcpy(n, _indexes, sizeof(NSUInteger) * _length);
    n[_length] = index;
    p = [NSIndexPath indexPathWithIndexes:n length:_length + 1];
    free(n);
    return p;
}

- (NSIndexPath *)indexPathByRemovingLastIndex
{
    return _length > 1 ? [NSIndexPath indexPathWithIndexes:_indexes length:_length - 1] : [NSIndexPath indexPathWithIndexes:NULL length:0];
}

- (NSUInteger)indexAtPosition:(NSUInteger)position { return position < _length ? _indexes[position] : NSNotFound; }

- (void)getIndexes:(NSUInteger *)indexes range:(NSRange)range
{
    if (range.location + range.length <= _length)
        memcpy(indexes, _indexes + range.location, sizeof(NSUInteger) * range.length);
}

- (NSComparisonResult)compare:(NSIndexPath *)other
{
    NSUInteger n = MIN(_length, other->_length);

    for (NSUInteger i = 0; i < n; i++) {
        if (_indexes[i] != other->_indexes[i])
            return _indexes[i] < other->_indexes[i] ? NSOrderedAscending : NSOrderedDescending;
    }
    return _length == other->_length ? NSOrderedSame : (_length < other->_length ? NSOrderedAscending : NSOrderedDescending);
}

- (BOOL)isEqual:(id)object
{
    return [object isKindOfClass:[NSIndexPath class]] && [self compare:object] == NSOrderedSame;
}

- (NSUInteger)hash
{
    NSUInteger h = _length;

    for (NSUInteger i = 0; i < _length; i++)
        h = h * 31 + _indexes[i];
    return h;
}

- (NSString *)description
{
    NSMutableString *s = [NSMutableString stringWithString:@"<NSIndexPath:"];

    for (NSUInteger i = 0; i < _length; i++)
        [s appendFormat:@" %lu", (unsigned long)_indexes[i]];
    return [s stringByAppendingString:@">"];
}
@end

@implementation NSIndexPath (NSCollectionViewAdditions)
+ (instancetype)indexPathForItem:(NSInteger)item inSection:(NSInteger)section
{
    NSUInteger i[2] = { (NSUInteger)section, (NSUInteger)item };
    return [self indexPathWithIndexes:i length:2];
}
- (NSInteger)item { return _length > 1 ? (NSInteger)_indexes[1] : 0; }
- (NSInteger)section { return _length > 0 ? (NSInteger)_indexes[0] : 0; }
@end

@implementation NSRelativeDateTimeFormatter
@synthesize dateTimeStyle = _dateTimeStyle, unitsStyle = _unitsStyle, formattingContext = _formattingContext;
@synthesize calendar = _calendar, locale = _locale;

- (void)dealloc { [_calendar release]; [_locale release]; [super dealloc]; }

static NSString *phrase(long n, NSString *unit, NSString *shortUnit, NSInteger style, BOOL future)
{
    NSString *u = style >= NSRelativeDateTimeFormatterUnitsStyleShort ? shortUnit : (n == 1 ? unit : [unit stringByAppendingString:@"s"]);
    NSString *sep = style == NSRelativeDateTimeFormatterUnitsStyleAbbreviated ? @"" : @" ";

    return future ? [NSString stringWithFormat:@"in %ld%@%@", n, sep, u] : [NSString stringWithFormat:@"%ld%@%@ ago", n, sep, u];
}

- (NSString *)localizedStringFromTimeInterval:(NSTimeInterval)t
{
    BOOL future = t > 0;
    double a = future ? t : -t;
    long n;

    if (_dateTimeStyle == NSRelativeDateTimeFormatterStyleNamed && a < 1)
        return @"now";
    if (a < 60) {
        n = (long)a;
        return phrase(n, @"second", @"sec.", _unitsStyle, future);
    }
    if (a < 3600) {
        n = (long)(a / 60);
        return phrase(n, @"minute", @"min.", _unitsStyle, future);
    }
    if (a < 86400) {
        n = (long)(a / 3600);
        return phrase(n, @"hour", @"hr.", _unitsStyle, future);
    }
    n = (long)(a / 86400);
    if (_dateTimeStyle == NSRelativeDateTimeFormatterStyleNamed && n == 1)
        return future ? @"tomorrow" : @"yesterday";
    if (n < 7)
        return phrase(n, @"day", @"days", _unitsStyle, future);
    if (n < 30) {
        n /= 7;
        return phrase(n, @"week", @"wk.", _unitsStyle, future);
    }
    if (n < 365) {
        n /= 30;
        return phrase(n, @"month", @"mo.", _unitsStyle, future);
    }
    return phrase(n / 365, @"year", @"yr.", _unitsStyle, future);
}

- (NSString *)localizedStringForDate:(NSDate *)date relativeToDate:(NSDate *)referenceDate
{
    return [self localizedStringFromTimeInterval:[date timeIntervalSinceDate:referenceDate]];
}

- (NSString *)stringForObjectValue:(id)obj
{
    return [obj isKindOfClass:[NSDate class]] ? [self localizedStringForDate:obj relativeToDate:[NSDate date]] : nil;
}
@end

@implementation NSBackgroundActivityScheduler
@synthesize identifier = _identifier, qualityOfService = _qos, repeats = _repeats, interval = _interval, tolerance = _tolerance;

- (instancetype)initWithIdentifier:(NSString *)identifier
{
    if ((self = [super init])) {
        _identifier = [identifier copy];
        _interval = 15 * 60;
        _tolerance = 0;
    }
    return self;
}

- (void)dealloc
{
    [self invalidate];
    [_identifier release];
    [super dealloc];
}

- (void)scheduleWithBlock:(void (^)(void (^)(NSInteger)))block
{
    void (^b)(void (^)(NSInteger)) = [block copy];
    dispatch_source_t t;

    [self invalidate];
    _invalid = NO;
    t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(0, 0));
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(_interval * NSEC_PER_SEC)),
                              _repeats ? (uint64_t)(_interval * NSEC_PER_SEC) : DISPATCH_TIME_FOREVER,
                              (uint64_t)(_tolerance * NSEC_PER_SEC));
    dispatch_source_set_event_handler(t, ^{
        b(^(NSInteger result) { });
        if (!_repeats)
            dispatch_source_cancel(t);
    });
    dispatch_source_set_cancel_handler(t, ^{ [b release]; });
    _timer = t;
    dispatch_resume(t);
}

- (void)invalidate
{
    if (_timer) {
        dispatch_source_cancel((dispatch_source_t)_timer);
        dispatch_release((dispatch_source_t)_timer);
        _timer = NULL;
    }
    _invalid = YES;
}

- (BOOL)shouldDefer { return NO; }
@end

// the string for an HFS type code is the four characters in single quotes
NSString *NSFileTypeForHFSTypeCode(uint32_t code)
{
    char c[4] = { (char)(code >> 24), (char)(code >> 16), (char)(code >> 8), (char)code };

    return [NSString stringWithFormat:@"'%c%c%c%c'", c[0], c[1], c[2], c[3]];
}

// the reverse, 0 for anything that is not four characters in single quotes
uint32_t NSHFSTypeCodeFromFileType(NSString *type)
{
    NSData *d = [type dataUsingEncoding:NSMacOSRomanStringEncoding];
    const uint8_t *c = [d bytes];

    if ([d length] != 6 || c[0] != '\'' || c[5] != '\'')
        return 0;
    return (uint32_t)c[1] << 24 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 8 | c[4];
}

// files here carry no HFS type
NSString *NSHFSTypeOfFile(NSString *path) { return nil; }

// what NSDictionaryOfVariableBindings(a, b) expands to: the names come as one comma separated string, the values follow
NSDictionary *_NSDictionaryOfVariableBindings(NSString *names, ...)
{
    NSArray *keys = [names componentsSeparatedByString:@","];
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    va_list ap;

    va_start(ap, names);
    for (NSString *k in keys) {
        id v = va_arg(ap, id);

        if (v)
            [d setObject:v forKey:[k stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]]];
    }
    va_end(ap);
    return d;
}

// CoreFoundation defines this too, and the WebAssembly build links both into one program
#ifndef __EMSCRIPTEN__
NSString *const NSURLFileResourceTypeKey = @"NSURLFileResourceTypeKey";
#endif
NSString *const NSURLFileResourceTypeSymbolicLink = @"NSURLFileResourceTypeSymbolicLink";
NSString *const NSURLIsApplicationKey = @"NSURLIsApplicationKey";
NSString *const NSURLIsExecutableKey = @"NSURLIsExecutableKey";
NSString *const NSURLIsHiddenKey = @"NSURLIsHiddenKey";
NSString *const NSURLIsPackageKey = @"NSURLIsPackageKey";
#ifndef __EMSCRIPTEN__
NSString *const NSURLIsVolumeKey = @"NSURLIsVolumeKey";
#endif
NSString *const NSURLParentDirectoryURLKey = @"NSURLParentDirectoryURLKey";
#ifndef __EMSCRIPTEN__
NSString *const NSURLVolumeIsInternalKey = @"NSURLVolumeIsInternalKey";
#endif
#ifndef __EMSCRIPTEN__
NSString *const NSURLVolumeIsLocalKey = @"NSURLVolumeIsLocalKey";
#endif

NSString *const NSURLIsRegularFileKey = @"NSURLIsRegularFileKey";

@implementation NSPointerArray

+ (NSPointerArray *)pointerArrayWithOptions:(NSUInteger)options { return [[[self alloc] initWithOptions:options] autorelease]; }
+ (NSPointerArray *)strongObjectsPointerArray { return [self pointerArrayWithOptions:0]; }
+ (NSPointerArray *)weakObjectsPointerArray { return [self pointerArrayWithOptions:5]; }

- (instancetype)initWithOptions:(NSUInteger)options
{
    if ((self = [super init]))
        _options = options;
    return self;
}

- (BOOL)retains { return _options == 0; }

- (void)dealloc
{
    if ([self retains]) {
        for (NSUInteger i = 0; i < _count; i++)
            [(id)_items[i] release];
    }
    free(_items);
    [super dealloc];
}

- (NSUInteger)count { return _count; }

- (void)grow:(NSUInteger)n
{
    if (n <= _capacity)
        return;
    NSUInteger cap = _capacity ? _capacity * 2 : 8;
    while (cap < n)
        cap *= 2;
    _items = realloc(_items, sizeof(void *) * cap);
    _capacity = cap;
}

- (void *)pointerAtIndex:(NSUInteger)index
{
    if (index >= _count)
        [NSException raise:NSRangeException format:@"index %lu beyond bounds %lu", (unsigned long)index, (unsigned long)_count];
    return _items[index];
}

- (void)insertPointer:(void *)item atIndex:(NSUInteger)index
{
    if (index > _count)
        [NSException raise:NSRangeException format:@"index %lu beyond bounds %lu", (unsigned long)index, (unsigned long)_count];
    [self grow:_count + 1];
    memmove(_items + index + 1, _items + index, sizeof(void *) * (_count - index));
    _items[index] = [self retains] ? [(id)item retain] : item;
    _count++;
}

- (void)addPointer:(void *)pointer { [self insertPointer:pointer atIndex:_count]; }

- (void)removePointerAtIndex:(NSUInteger)index
{
    void *old = [self pointerAtIndex:index];

    memmove(_items + index, _items + index + 1, sizeof(void *) * (_count - index - 1));
    _count--;
    if ([self retains])
        [(id)old release];
}

- (void)replacePointerAtIndex:(NSUInteger)index withPointer:(void *)item
{
    void *old = [self pointerAtIndex:index];

    _items[index] = [self retains] ? [(id)item retain] : item;
    if ([self retains])
        [(id)old release];
}

- (void)setCount:(NSUInteger)count
{
    while (_count > count)
        [self removePointerAtIndex:_count - 1];
    [self grow:count];
    while (_count < count)
        _items[_count++] = NULL;
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id *)stackbuf
                                    count:(NSUInteger)len
{
    if (state->state >= _count)
        return 0;
    state->mutationsPtr = (unsigned long *)self;
    NSUInteger n = 0;
    while (state->state < _count && n < len)
        stackbuf[n++] = (id)_items[state->state++];
    state->itemsPtr = stackbuf;
    return n;
}

- (void)compact
{
    for (NSUInteger i = _count; i > 0; i--) {
        if (_items[i - 1] == NULL)
            [self removePointerAtIndex:i - 1];
    }
}

- (NSArray *)allObjects
{
    NSMutableArray *a = [NSMutableArray array];

    for (NSUInteger i = 0; i < _count; i++) {
        if (_items[i])
            [a addObject:(id)_items[i]];
    }
    return a;
}
@end

// a case-insensitive match against a pattern where * is any run of characters and ? is any single one
static BOOL likeMatch(const unichar *s, NSUInteger sn, const unichar *p, NSUInteger pn)
{
    while (pn) {
        if (*p == '*') {
            while (pn && *p == '*') { p++; pn--; }
            if (!pn)
                return YES;
            for (NSUInteger i = 0; i <= sn; i++) {
                if (likeMatch(s + i, sn - i, p, pn))
                    return YES;
            }
            return NO;
        }
        if (!sn)
            return NO;
        if (*p != '?' && [[NSString stringWithCharacters:p length:1] caseInsensitiveCompare:[NSString stringWithCharacters:s length:1]] != NSOrderedSame)
            return NO;
        s++; sn--; p++; pn--;
    }
    return sn == 0;
}

@implementation NSString (PDLike)
- (BOOL)isCaseInsensitiveLike:(NSString *)pattern
{
    NSUInteger sn = [self length], pn = [pattern length];
    unichar *s = malloc(sizeof(unichar) * (sn + 1)), *p = malloc(sizeof(unichar) * (pn + 1));
    BOOL r;

    [self getCharacters:s range:NSMakeRange(0, sn)];
    [pattern getCharacters:p range:NSMakeRange(0, pn)];
    r = likeMatch(s, sn, p, pn);
    free(s);
    free(p);
    return r;
}
@end

@implementation NSDate (NSExtraComparisons)

- (NSDate *)earlierDate:(NSDate *)anotherDate
{
    return [self compare:anotherDate] == NSOrderedDescending ? anotherDate : self;
}

- (NSDate *)laterDate:(NSDate *)anotherDate
{
    return [self compare:anotherDate] == NSOrderedAscending ? anotherDate : self;
}

@end

@implementation NSString (NSExtraStrings)

// the order Finder lists names in: digit runs by value, case and accents ignored
- (NSComparisonResult)localizedStandardCompare:(NSString *)string
{
    return [self compare:string options:NSNumericSearch | NSCaseInsensitiveSearch | 128 range:NSMakeRange(0, [self length])];
}

- (void)enumerateLinesUsingBlock:(void (^)(NSString *line, BOOL *stop))block
{
    NSUInteger n = [self length], start = 0, i = 0;
    BOOL stop = NO;

    while (start <= n && !stop) {
        for (i = start; i < n; i++) {
            unichar c = [self characterAtIndex:i];
            if (c == '\n' || c == '\r' || c == 0x2028 || c == 0x2029 || c == 0x85)
                break;
        }
        if (i == n && start == n)
            break;
        block([self substringWithRange:NSMakeRange(start, i - start)], &stop);
        if (i < n && [self characterAtIndex:i] == '\r' && i + 1 < n && [self characterAtIndex:i + 1] == '\n')
            i++;
        start = i + 1;
    }
}

@end

@implementation NSDateFormatter (NSExtraFormatting)

+ (NSString *)localizedStringFromDate:(NSDate *)date dateStyle:(NSDateFormatterStyle)dateStyle timeStyle:(NSDateFormatterStyle)timeStyle
{
    NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];

    [f setDateStyle:dateStyle];
    [f setTimeStyle:timeStyle];
    return [f stringFromDate:date];
}

@end

@implementation NSURL (NSExtraURLs)

+ (instancetype)fileURLWithFileSystemRepresentation:(const char *)path isDirectory:(BOOL)isDir relativeToURL:(NSURL *)baseURL
{
    NSString *p = [NSString stringWithUTF8String:path];

    if (![p hasPrefix:@"/"] && baseURL != nil)
        p = [[baseURL path] stringByAppendingPathComponent:p];
    return [NSURL fileURLWithPath:p isDirectory:isDir];
}

- (NSURL *)filePathURL
{
    return [self isFileURL] ? [NSURL fileURLWithPath:[self path]] : nil;
}

- (NSURL *)URLByStandardizingPath
{
    if (![self isFileURL])
        return self;
    return [NSURL fileURLWithPath:[[self path] stringByStandardizingPath] isDirectory:[self hasDirectoryPath]];
}

- (NSURL *)URLByResolvingSymlinksInPath
{
    return [self isFileURL] ? [NSURL fileURLWithPath:[[self path] stringByResolvingSymlinksInPath]] : self;
}

@end

@implementation NSDictionary (NSExtraSearching)

- (NSSet *)keysOfEntriesPassingTest:(BOOL (^)(id key, id obj, BOOL *stop))predicate
{
    return [self keysOfEntriesWithOptions:0 passingTest:predicate];
}

- (NSSet *)keysOfEntriesWithOptions:(NSEnumerationOptions)opts passingTest:(BOOL (^)(id key, id obj, BOOL *stop))predicate
{
    NSMutableSet *keys = [NSMutableSet setWithCapacity:0];
    __block BOOL stop = NO;

    for (id key in self) {
        if (predicate(key, [self objectForKey:key], &stop))
            [keys addObject:key];
        if (stop)
            break;
    }
    return keys;
}

- (NSArray *)objectsForKeys:(NSArray *)keys notFoundMarker:(id)marker
{
    NSMutableArray *objects = [NSMutableArray arrayWithCapacity:[keys count]];

    for (id key in keys) {
        id object = [self objectForKey:key];
        [objects addObject:object != nil ? object : marker];
    }
    return objects;
}

@end

@implementation NSData (NSExtraRanges)

// the bytes are contiguous here, so there is one range
- (void)enumerateByteRangesUsingBlock:(void (^)(const void *bytes, NSRange byteRange, BOOL *stop))block
{
    BOOL stop = NO;

    block([self bytes], NSMakeRange(0, [self length]), &stop);
}

@end

// the compiler leaves out a protocol that no class here adopts, an app that looks it up by name would find nothing
__attribute__((used)) static void keepProtocols(void)
{
    Protocol *const protocols[] = {
        @protocol(NSMachPortDelegate), @protocol(NSMetadataQueryDelegate), @protocol(NSNetServiceBrowserDelegate),
        @protocol(NSNetServiceDelegate), @protocol(NSPortDelegate), @protocol(NSStreamDelegate),
        @protocol(NSURLAuthenticationChallengeSender), @protocol(NSURLProtocolClient), @protocol(NSURLSessionDataDelegate),
        @protocol(NSURLSessionDelegate), @protocol(NSURLSessionTaskDelegate),
    };

    (void)protocols;
}
