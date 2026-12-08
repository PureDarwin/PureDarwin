// NSFoundationExtras.h - NSIndexPath, relative date text and background activity timers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSFormatter.h>
#import <Foundation/NSDateFormatter.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSSet.h>
#import <Foundation/NSData.h>
#import <Foundation/NSRegularExpression.h>

@class NSString, NSArray, NSCalendar, NSLocale;

NS_ASSUME_NONNULL_BEGIN


// an immutable path of indexes
@interface NSIndexPath : NSObject <NSCopying> {
    NSUInteger *_indexes;
    NSUInteger _length;
}
+ (instancetype)indexPathWithIndex:(NSUInteger)index;
+ (instancetype)indexPathWithIndexes:(const NSUInteger *)indexes length:(NSUInteger)length;
- (instancetype)initWithIndex:(NSUInteger)index;
- (instancetype)initWithIndexes:(const NSUInteger *)indexes length:(NSUInteger)length;
- (NSIndexPath *)indexPathByAddingIndex:(NSUInteger)index;
- (NSIndexPath *)indexPathByRemovingLastIndex;
- (NSUInteger)indexAtPosition:(NSUInteger)position;
- (NSUInteger)length;
- (void)getIndexes:(NSUInteger *)indexes range:(NSRange)positionRange;
- (NSComparisonResult)compare:(NSIndexPath *)otherObject;
@end

@interface NSIndexPath (NSCollectionViewAdditions)
+ (instancetype)indexPathForItem:(NSInteger)item inSection:(NSInteger)section;
@property (readonly) NSInteger item;
@property (readonly) NSInteger section;
@end

enum { NSRelativeDateTimeFormatterStyleNumeric = 0, NSRelativeDateTimeFormatterStyleNamed = 1 };
enum { NSRelativeDateTimeFormatterUnitsStyleFull = 0, NSRelativeDateTimeFormatterUnitsStyleSpellOut = 1,
       NSRelativeDateTimeFormatterUnitsStyleShort = 2, NSRelativeDateTimeFormatterUnitsStyleAbbreviated = 3 };

// English only: "in 2 hours", "3 days ago", "yesterday"
@interface NSRelativeDateTimeFormatter : NSFormatter {
    NSInteger _dateTimeStyle, _unitsStyle, _formattingContext;
    NSCalendar *_calendar;
    NSLocale *_locale;
}
@property NSInteger dateTimeStyle;
@property NSInteger unitsStyle;
@property NSInteger formattingContext;
@property (copy) NSCalendar *calendar;
@property (copy) NSLocale *locale;
- (NSString *)localizedStringForDate:(NSDate *)date relativeToDate:(NSDate *)referenceDate;
- (NSString *)localizedStringFromTimeInterval:(NSTimeInterval)timeInterval;
@end

enum { NSBackgroundActivityResultFinished = 1, NSBackgroundActivityResultDeferred = 2 };

// runs its block on a global queue after the interval, again each interval when it repeats
@interface NSBackgroundActivityScheduler : NSObject {
    NSString *_identifier;
    NSTimeInterval _interval, _tolerance;
    BOOL _repeats, _invalid;
    NSInteger _qos;
    void *_timer;
}
- (instancetype)initWithIdentifier:(NSString *)identifier;
@property (readonly, copy) NSString *identifier;
@property NSInteger qualityOfService;
@property BOOL repeats;
@property NSTimeInterval interval;
@property NSTimeInterval tolerance;
- (void)scheduleWithBlock:(void (^)(void (^completionHandler)(NSInteger result)))block;
- (void)invalidate;
- (BOOL)shouldDefer;
@end

// an array of pointers: object pointers are retained with the default options, any other memory option stores them as is
@interface NSPointerArray : NSObject {
    void **_items;
    NSUInteger _count, _capacity;
    NSUInteger _options;
}
+ (NSPointerArray *)pointerArrayWithOptions:(NSUInteger)options;
+ (NSPointerArray *)strongObjectsPointerArray;
+ (NSPointerArray *)weakObjectsPointerArray;
- (instancetype)initWithOptions:(NSUInteger)options;
- (NSUInteger)count;
- (void)setCount:(NSUInteger)count;
- (void *)pointerAtIndex:(NSUInteger)index;
- (void)addPointer:(void *)pointer;
- (void)removePointerAtIndex:(NSUInteger)index;
- (void)insertPointer:(void *)item atIndex:(NSUInteger)index;
- (void)replacePointerAtIndex:(NSUInteger)index withPointer:(void *)item;
- (void)compact;
- (NSArray *)allObjects;
@end

FOUNDATION_EXPORT NSString *NSFileTypeForHFSTypeCode(uint32_t hfsTypeCode);
FOUNDATION_EXPORT NSDictionary *_NSDictionaryOfVariableBindings(NSString *commaSeparatedKeysString, ...);
#define NSDictionaryOfVariableBindings(...) _NSDictionaryOfVariableBindings(@#__VA_ARGS__, __VA_ARGS__, nil)

// small Foundation conveniences the system headers declare in categories
@interface NSDate (NSExtraComparisons)
- (NSDate *)earlierDate:(NSDate *)anotherDate;
- (NSDate *)laterDate:(NSDate *)anotherDate;
@end

@interface NSString (NSExtraStrings)
- (NSComparisonResult)localizedStandardCompare:(NSString *)string;
- (void)enumerateLinesUsingBlock:(void (^)(NSString *line, BOOL *stop))block;
@end

@interface NSDateFormatter (NSExtraFormatting)
+ (NSString *)localizedStringFromDate:(NSDate *)date dateStyle:(NSDateFormatterStyle)dateStyle timeStyle:(NSDateFormatterStyle)timeStyle;
@end

@interface NSURL (NSExtraURLs)
+ (instancetype)fileURLWithFileSystemRepresentation:(const char *)path isDirectory:(BOOL)isDir relativeToURL:(NSURL *)baseURL;
- (NSURL *)filePathURL;
- (NSURL *)URLByResolvingSymlinksInPath;
@end

@interface NSDictionary (NSExtraSearching)
- (NSSet *)keysOfEntriesPassingTest:(BOOL (^)(id key, id obj, BOOL *stop))predicate;
- (NSSet *)keysOfEntriesWithOptions:(NSEnumerationOptions)opts passingTest:(BOOL (^)(id key, id obj, BOOL *stop))predicate;
- (NSArray *)objectsForKeys:(NSArray *)keys notFoundMarker:(id)marker;
@end

@interface NSData (NSExtraRanges)
- (void)enumerateByteRangesUsingBlock:(void (^)(const void *bytes, NSRange byteRange, BOOL *stop))block;
@end

@interface NSRegularExpression (NSExtraReplacing)
- (NSUInteger)replaceMatchesInString:(NSMutableString *)string options:(NSMatchingOptions)options range:(NSRange)range
                        withTemplate:(NSString *)templ;
@end


NS_ASSUME_NONNULL_END
