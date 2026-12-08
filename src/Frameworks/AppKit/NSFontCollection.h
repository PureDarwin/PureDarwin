// NSFontCollection.h - a named set of font descriptors
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@class NSFontDescriptor;

typedef NSString *NSFontCollectionName;

@interface NSFontCollection : NSObject <NSCopying, NSMutableCopying, NSCoding> {
    NSArray *_queryDescriptors;
    NSArray *_exclusionDescriptors;
}
+ (NSFontCollection *)fontCollectionWithDescriptors:(NSArray<NSFontDescriptor *> *)queryDescriptors;
+ (NSFontCollection *)fontCollectionWithAllAvailableDescriptors;
+ (NSFontCollection *)fontCollectionWithLocale:(NSLocale *)locale;
+ (NSFontCollection *)fontCollectionWithName:(NSFontCollectionName)name;
@property (readonly, copy) NSArray<NSFontDescriptor *> *queryDescriptors;
@property (readonly, copy) NSArray<NSFontDescriptor *> *exclusionDescriptors;
@property (readonly, copy) NSArray<NSFontDescriptor *> *matchingDescriptors;
@end

@interface NSMutableFontCollection : NSFontCollection
@property (copy) NSArray<NSFontDescriptor *> *queryDescriptors;
@property (copy) NSArray<NSFontDescriptor *> *exclusionDescriptors;
@end
