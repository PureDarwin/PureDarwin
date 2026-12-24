/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSIndexSet.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSData.h>
#include <CoreFoundation/CFByteOrder.h>
#include <stdlib.h>
#include <string.h>

/* Stored as a sorted, non-overlapping, non-adjacent run of ranges. Adjacent
 * runs are always coalesced, so equality is a plain memcmp of the runs. */

#define NSNotFoundIndex ((NSUInteger)NSIntegerMax)

@implementation NSIndexSet

static void ensureCapacity(NSIndexSet *self, NSUInteger needed) {
    if (needed <= self->_rangeCapacity) {
        return;
    }
    NSUInteger capacity = (self->_rangeCapacity == 0) ? 4 : self->_rangeCapacity;
    while (capacity < needed) {
        capacity *= 2;
    }
    self->_ranges = realloc(self->_ranges, capacity * sizeof(NSRange));
    self->_rangeCapacity = capacity;
}

static void insertRangeAt(NSIndexSet *self, NSUInteger at, NSRange range) {
    ensureCapacity(self, self->_rangeCount + 1);
    memmove(&self->_ranges[at + 1], &self->_ranges[at],
            (self->_rangeCount - at) * sizeof(NSRange));
    self->_ranges[at] = range;
    self->_rangeCount++;
}

static void removeRangeAt(NSIndexSet *self, NSUInteger at) {
    memmove(&self->_ranges[at], &self->_ranges[at + 1],
            (self->_rangeCount - at - 1) * sizeof(NSRange));
    self->_rangeCount--;
}

static void addRange(NSIndexSet *self, NSRange range) {
    if (range.length == 0) {
        return;
    }

    // indexes mostly come in order, then only the last run matters
    NSUInteger last = self->_rangeCount;
    NSUInteger i = last > 0 && self->_ranges[last - 1].location <= range.location ? last - 1 : 0;
    while (i < self->_rangeCount &&
           NSMaxRange(self->_ranges[i]) < range.location) {
        i++;
    }

    /* Merge with every run this range touches or bridges. */
    NSUInteger start = range.location;
    NSUInteger end = NSMaxRange(range);
    while (i < self->_rangeCount && self->_ranges[i].location <= end) {
        NSUInteger existingEnd = NSMaxRange(self->_ranges[i]);
        if (self->_ranges[i].location < start) {
            start = self->_ranges[i].location;
        }
        if (existingEnd > end) {
            end = existingEnd;
        }
        removeRangeAt(self, i);
    }
    insertRangeAt(self, i, NSMakeRange(start, end - start));
}

static void removeRange(NSIndexSet *self, NSRange range) {
    if (range.length == 0) {
        return;
    }
    NSUInteger removeEnd = NSMaxRange(range);

    for (NSUInteger i = 0; i < self->_rangeCount; ) {
        NSRange existing = self->_ranges[i];
        NSUInteger existingEnd = NSMaxRange(existing);

        if (existingEnd <= range.location || existing.location >= removeEnd) {
            i++;
            continue;
        }

        BOOL keepHead = existing.location < range.location;
        BOOL keepTail = existingEnd > removeEnd;

        if (keepHead && keepTail) {
            self->_ranges[i] = NSMakeRange(existing.location,
                                           range.location - existing.location);
            insertRangeAt(self, i + 1,
                          NSMakeRange(removeEnd, existingEnd - removeEnd));
            return;
        } else if (keepHead) {
            self->_ranges[i] = NSMakeRange(existing.location,
                                           range.location - existing.location);
            i++;
        } else if (keepTail) {
            self->_ranges[i] = NSMakeRange(removeEnd, existingEnd - removeEnd);
            i++;
        } else {
            removeRangeAt(self, i);
        }
    }
}

+ (instancetype)indexSet {
    return [[[self alloc] init] autorelease];
}

+ (instancetype)indexSetWithIndex:(NSUInteger)index {
    return [[[self alloc] initWithIndex:index] autorelease];
}

+ (instancetype)indexSetWithIndexesInRange:(NSRange)range {
    return [[[self alloc] initWithIndexesInRange:range] autorelease];
}

- (instancetype)initWithIndex:(NSUInteger)index {
    return [self initWithIndexesInRange:NSMakeRange(index, 1)];
}

- (instancetype)initWithIndexesInRange:(NSRange)range {
    self = [super init];
    if (self == nil) {
        return nil;
    }
    addRange(self, range);
    return self;
}

- (instancetype)initWithIndexSet:(NSIndexSet *)other {
    self = [super init];
    if (self == nil) {
        return nil;
    }
    if (other != nil && other->_rangeCount > 0) {
        ensureCapacity(self, other->_rangeCount);
        memcpy(_ranges, other->_ranges, other->_rangeCount * sizeof(NSRange));
        _rangeCount = other->_rangeCount;
    }
    return self;
}

- (void)dealloc {
    free(_ranges);
    [super dealloc];
}

- (NSUInteger)count {
    NSUInteger total = 0;

    for (NSUInteger i = 0; i < _rangeCount; i++) {
        total += _ranges[i].length;
    }
    return total;
}

- (NSUInteger)firstIndex {
    return (_rangeCount == 0) ? NSNotFoundIndex : _ranges[0].location;
}

- (NSUInteger)lastIndex {
    return (_rangeCount == 0) ? NSNotFoundIndex
                              : NSMaxRange(_ranges[_rangeCount - 1]) - 1;
}

- (BOOL)containsIndex:(NSUInteger)index {
    for (NSUInteger i = 0; i < _rangeCount; i++) {
        if (index < _ranges[i].location) {
            return NO;
        }
        if (index < NSMaxRange(_ranges[i])) {
            return YES;
        }
    }
    return NO;
}

- (BOOL)containsIndexesInRange:(NSRange)range {
    for (NSUInteger i = range.location; i < NSMaxRange(range); i++) {
        if (![self containsIndex:i]) {
            return NO;
        }
    }
    return YES;
}

- (BOOL)containsIndexes:(NSIndexSet *)other {
    if (other == nil) {
        return YES;
    }
    for (NSUInteger i = 0; i < other->_rangeCount; i++) {
        if (![self containsIndexesInRange:other->_ranges[i]]) {
            return NO;
        }
    }
    return YES;
}

- (BOOL)isEqualToIndexSet:(NSIndexSet *)other {
    if (other == nil || other->_rangeCount != _rangeCount) {
        return NO;
    }
    return memcmp(_ranges, other->_ranges, _rangeCount * sizeof(NSRange)) == 0;
}

- (BOOL)isEqual:(id)other {
    if (![other isKindOfClass:[NSIndexSet class]]) {
        return NO;
    }
    return [self isEqualToIndexSet:other];
}

- (NSUInteger)indexGreaterThanIndex:(NSUInteger)index {
    return [self indexGreaterThanOrEqualToIndex:index + 1];
}

- (NSUInteger)indexGreaterThanOrEqualToIndex:(NSUInteger)index {
    for (NSUInteger i = 0; i < _rangeCount; i++) {
        if (index < _ranges[i].location) {
            return _ranges[i].location;
        }
        if (index < NSMaxRange(_ranges[i])) {
            return index;
        }
    }
    return NSNotFoundIndex;
}

- (NSUInteger)indexLessThanIndex:(NSUInteger)index {
    if (index == 0) {
        return NSNotFoundIndex;
    }
    return [self indexLessThanOrEqualToIndex:index - 1];
}

- (NSUInteger)indexLessThanOrEqualToIndex:(NSUInteger)index {
    for (NSUInteger i = _rangeCount; i > 0; i--) {
        NSRange range = _ranges[i - 1];

        if (index >= NSMaxRange(range)) {
            return NSMaxRange(range) - 1;
        }
        if (index >= range.location) {
            return index;
        }
    }
    return NSNotFoundIndex;
}

- (NSUInteger)getIndexes:(NSUInteger *)buffer
                maxCount:(NSUInteger)maxCount
            inIndexRange:(NSRangePointer)range {
    NSUInteger written = 0;
    NSUInteger from = (range != NULL) ? range->location : 0;
    NSUInteger to = (range != NULL) ? NSMaxRange(*range) : NSNotFoundIndex;

    for (NSUInteger i = 0; i < _rangeCount && written < maxCount; i++) {
        for (NSUInteger v = _ranges[i].location;
             v < NSMaxRange(_ranges[i]) && written < maxCount; v++) {
            if (v < from) {
                continue;
            }
            if (v >= to) {
                break;
            }
            buffer[written++] = v;
        }
    }
    if (range != NULL) {
        NSUInteger next = (written > 0) ? buffer[written - 1] + 1 : to;
        range->location = next;
        range->length = (to > next) ? to - next : 0;
    }
    return written;
}

- (id)copyWithZone:(NSZone *)zone {
    return [[NSIndexSet alloc] initWithIndexSet:self];
}

- (id)mutableCopyWithZone:(NSZone *)zone {
    return [[NSMutableIndexSet alloc] initWithIndexSet:self];
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

// PD's own keys, the runs as little endian pairs of location and length
- (void)encodeWithCoder:(NSCoder *)coder {
    NSMutableData *runs = [NSMutableData dataWithCapacity:_rangeCount * 16];

    for (NSUInteger i = 0; i < _rangeCount; i++) {
        uint64_t run[2] = { CFSwapInt64HostToLittle(_ranges[i].location), CFSwapInt64HostToLittle(_ranges[i].length) };

        [runs appendBytes:run length:sizeof(run)];
    }
    [coder encodeObject:runs forKey:@"PD.runs"];
}

- (id)initWithCoder:(NSCoder *)coder {
    if ((self = [self init]) == nil)
        return nil;

    NSData *runs = [coder containsValueForKey:@"PD.runs"] ? [coder decodeObjectForKey:@"PD.runs"] : nil;
    for (NSUInteger at = 0; at + 16 <= [runs length]; at += 16) {
        uint64_t run[2];

        [runs getBytes:run range:NSMakeRange(at, 16)];
        run[0] = CFSwapInt64LittleToHost(run[0]), run[1] = CFSwapInt64LittleToHost(run[1]);
        if (run[0] < NSNotFoundIndex && run[1] <= NSNotFoundIndex - run[0])
            addRange(self, NSMakeRange(run[0], run[1]));
    }
    return self;
}

- (void)enumerateIndexesUsingBlock:(void (^)(NSUInteger index, BOOL *stop))block {
    [self enumerateIndexesWithOptions:0 usingBlock:block];
}

- (void)enumerateIndexesWithOptions:(NSEnumerationOptions)options
                         usingBlock:(void (^)(NSUInteger index, BOOL *stop))block {
    if (block == nil) {
        return;
    }

    BOOL stop = NO;

    if ((options & NSEnumerationReverse) != 0) {
        NSUInteger index = [self lastIndex];

        while (index != NSNotFound) {
            block(index, &stop);
            if (stop) {
                return;
            }
            index = [self indexLessThanIndex:index];
        }
        return;
    }

    NSUInteger index = [self firstIndex];

    while (index != NSNotFound) {
        block(index, &stop);
        if (stop) {
            return;
        }
        index = [self indexGreaterThanIndex:index];
    }
}

static const NSRange everyIndex = {0, NSNotFoundIndex};

// the block may change a mutable set, so the runs are copied first
- (void)enumerateRangesInRange:(NSRange)range options:(NSEnumerationOptions)options
                    usingBlock:(void (^)(NSRange range, BOOL *stop))block {
    NSUInteger count = _rangeCount;
    NSRange *runs = count > 0 ? malloc(count * sizeof(NSRange)) : NULL;
    BOOL stop = NO;

    if (count > 0)
        memcpy(runs, _ranges, count * sizeof(NSRange));
    for (NSUInteger i = 0; i < count && !stop; i++) {
        NSRange run = NSIntersectionRange(runs[(options & NSEnumerationReverse) ? count - 1 - i : i], range);

        if (run.length > 0)
            block(run, &stop);
    }
    free(runs);
}

- (void)enumerateRangesWithOptions:(NSEnumerationOptions)options usingBlock:(void (^)(NSRange range, BOOL *stop))block {
    [self enumerateRangesInRange:everyIndex options:options usingBlock:block];
}

- (void)enumerateRangesUsingBlock:(void (^)(NSRange range, BOOL *stop))block {
    [self enumerateRangesInRange:everyIndex options:0 usingBlock:block];
}

- (void)enumerateIndexesInRange:(NSRange)range options:(NSEnumerationOptions)options
                     usingBlock:(void (^)(NSUInteger index, BOOL *stop))block {
    [self enumerateRangesInRange:range options:options usingBlock:^(NSRange run, BOOL *stop) {
        for (NSUInteger i = 0; i < run.length && !*stop; i++)
            block((options & NSEnumerationReverse) ? NSMaxRange(run) - 1 - i : run.location + i, stop);
    }];
}

- (NSUInteger)countOfIndexesInRange:(NSRange)range {
    NSUInteger total = 0;

    for (NSUInteger i = 0; i < _rangeCount; i++)
        total += NSIntersectionRange(_ranges[i], range).length;
    return total;
}

- (BOOL)intersectsIndexesInRange:(NSRange)range {
    return [self countOfIndexesInRange:range] > 0;
}

- (NSUInteger)indexInRange:(NSRange)range options:(NSEnumerationOptions)options
               passingTest:(BOOL (^)(NSUInteger index, BOOL *stop))predicate {
    __block NSUInteger found = NSNotFound;

    [self enumerateIndexesInRange:range options:options usingBlock:^(NSUInteger index, BOOL *stop) {
        if (predicate(index, stop)) {
            found = index;
            *stop = YES;
        }
    }];
    return found;
}

- (NSUInteger)indexWithOptions:(NSEnumerationOptions)options passingTest:(BOOL (^)(NSUInteger index, BOOL *stop))predicate {
    return [self indexInRange:everyIndex options:options passingTest:predicate];
}

- (NSUInteger)indexPassingTest:(BOOL (^)(NSUInteger index, BOOL *stop))predicate {
    return [self indexInRange:everyIndex options:0 passingTest:predicate];
}

- (NSIndexSet *)indexesInRange:(NSRange)range options:(NSEnumerationOptions)options
                   passingTest:(BOOL (^)(NSUInteger index, BOOL *stop))predicate {
    NSMutableIndexSet *found = [[NSMutableIndexSet alloc] init];
    NSIndexSet *result;

    [self enumerateIndexesInRange:range options:options usingBlock:^(NSUInteger index, BOOL *stop) {
        if (predicate(index, stop))
            [found addIndex:index];
    }];
    result = [[found copy] autorelease];
    [found release];
    return result;
}

- (NSIndexSet *)indexesWithOptions:(NSEnumerationOptions)options passingTest:(BOOL (^)(NSUInteger index, BOOL *stop))predicate {
    return [self indexesInRange:everyIndex options:options passingTest:predicate];
}

- (NSIndexSet *)indexesPassingTest:(BOOL (^)(NSUInteger index, BOOL *stop))predicate {
    return [self indexesInRange:everyIndex options:0 passingTest:predicate];
}

@end

@implementation NSMutableIndexSet

- (void)addIndex:(NSUInteger)index {
    addRange(self, NSMakeRange(index, 1));
}

- (void)addIndexesInRange:(NSRange)range {
    addRange(self, range);
}

- (void)addIndexes:(NSIndexSet *)other {
    if (other == nil) {
        return;
    }
    [other enumerateRangesUsingBlock:^(NSRange range, BOOL *stop) {
        addRange(self, range);
    }];
}

- (void)removeIndex:(NSUInteger)index {
    removeRange(self, NSMakeRange(index, 1));
}

- (void)removeIndexesInRange:(NSRange)range {
    removeRange(self, range);
}

- (void)removeIndexes:(NSIndexSet *)other {
    if (other == nil) {
        return;
    }
    [other enumerateRangesUsingBlock:^(NSRange range, BOOL *stop) {
        removeRange(self, range);
    }];
}

- (void)removeAllIndexes {
    _rangeCount = 0;
}


// indexes from START on move by DELTA. Moving down drops the ones the shift lands on, as Cocoa does
- (void)shiftIndexesStartingAtIndex:(NSUInteger)start by:(NSInteger)delta {
    NSRange *runs = _ranges;
    NSUInteger count = _rangeCount, down = delta < 0 ? -(NSUInteger)delta : 0, kept = start > down ? start - down : 0;

    if (count == 0 || delta == 0)
        return;
    _ranges = NULL;
    _rangeCount = _rangeCapacity = 0;
    for (NSUInteger i = 0; i < count; i++) {
        NSUInteger first = runs[i].location, end = NSMaxRange(runs[i]);

        if (first < kept)
            addRange(self, NSMakeRange(first, MIN(end, kept) - first));
        // below zero there is nothing
        first = MAX(MAX(first, start), down);
        if (first < end)
            addRange(self, NSMakeRange(first + (NSUInteger)delta, end - first));
    }
    free(runs);
}

@end
