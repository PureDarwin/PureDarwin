// NSFontCollection.m - a named set of font descriptors
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSFontCollection.h>
#import <AppKit/NSFontDescriptor.h>
#import <AppKit/NSFontManager.h>

@implementation NSFontCollection

+ (NSFontCollection *)fontCollectionWithDescriptors:(NSArray<NSFontDescriptor *> *)queryDescriptors
{
    NSFontCollection *collection = [[[self alloc] init] autorelease];
    collection->_queryDescriptors = [queryDescriptors copy];
    return collection;
}

// one descriptor per installed family
+ (NSFontCollection *)fontCollectionWithAllAvailableDescriptors
{
    NSMutableArray *all = [NSMutableArray array];
    for (NSString *family in [[NSFontManager sharedFontManager] availableFontFamilies])
        [all addObject:[NSFontDescriptor fontDescriptorWithFontAttributes:@{ NSFontFamilyAttribute: family }]];
    return [self fontCollectionWithDescriptors:all];
}

+ (NSFontCollection *)fontCollectionWithLocale:(NSLocale *)locale
{
    return [self fontCollectionWithAllAvailableDescriptors];
}

// no named collections are kept here
+ (NSFontCollection *)fontCollectionWithName:(NSFontCollectionName)name
{
    return nil;
}

- (void)dealloc
{
    [_queryDescriptors release];
    [_exclusionDescriptors release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [self retain];
}

- (id)mutableCopyWithZone:(NSZone *)zone
{
    NSMutableFontCollection *copy = [[NSMutableFontCollection alloc] init];
    [copy setQueryDescriptors:_queryDescriptors];
    [copy setExclusionDescriptors:_exclusionDescriptors];
    return copy;
}

- (instancetype)initWithCoder:(NSCoder *)coder
{
    if ((self = [super init]) == nil)
        return nil;
    _queryDescriptors = [[coder decodeObjectForKey:@"NSQueryDescriptors"] copy];
    _exclusionDescriptors = [[coder decodeObjectForKey:@"NSExclusionDescriptors"] copy];
    return self;
}

- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:_queryDescriptors forKey:@"NSQueryDescriptors"];
    [coder encodeObject:_exclusionDescriptors forKey:@"NSExclusionDescriptors"];
}

- (NSArray<NSFontDescriptor *> *)queryDescriptors { return _queryDescriptors ? _queryDescriptors : @[]; }
- (NSArray<NSFontDescriptor *> *)exclusionDescriptors { return _exclusionDescriptors ? _exclusionDescriptors : @[]; }

// the query descriptors less the excluded ones
- (NSArray<NSFontDescriptor *> *)matchingDescriptors
{
    NSMutableArray *result = [NSMutableArray arrayWithArray:[self queryDescriptors]];
    [result removeObjectsInArray:[self exclusionDescriptors]];
    return result;
}

@end

@implementation NSMutableFontCollection

- (id)copyWithZone:(NSZone *)zone
{
    return [self mutableCopyWithZone:zone];
}

- (void)setQueryDescriptors:(NSArray<NSFontDescriptor *> *)descriptors
{
    descriptors = [descriptors copy];
    [_queryDescriptors release];
    _queryDescriptors = descriptors;
}

- (void)setExclusionDescriptors:(NSArray<NSFontDescriptor *> *)descriptors
{
    descriptors = [descriptors copy];
    [_exclusionDescriptors release];
    _exclusionDescriptors = descriptors;
}

@end
