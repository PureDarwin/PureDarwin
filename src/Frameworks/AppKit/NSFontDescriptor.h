/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <Foundation/NSObject.h>
#include <CoreFoundation/CFCGTypes.h>
#import <AppKit/AppKitExport.h>

@class NSDictionary, NSAffineTransform, NSArray, NSSet;

NS_ASSUME_NONNULL_BEGIN


APPKIT_EXPORT NSString *const NSFontNameAttribute;
APPKIT_EXPORT NSString *const NSFontFamilyAttribute;
APPKIT_EXPORT NSString *const NSFontSizeAttribute;
APPKIT_EXPORT NSString *const NSFontMatrixAttribute;
APPKIT_EXPORT NSString *const NSFontCharacterSetAttribute;
APPKIT_EXPORT NSString *const NSFontTraitsAttribute;
APPKIT_EXPORT NSString *const NSFontFaceAttribute;
APPKIT_EXPORT NSString *const NSFontFixedAdvanceAttribute;
APPKIT_EXPORT NSString *const NSFontVisibleNameAttribute;

typedef unsigned NSFontSymbolicTraits;

enum {
    NSFontItalicTrait = (1 << 0),
    NSFontBoldTrait = (1 << 1),
    NSFontExpandedTrait = (1 << 5),
    NSFontCondensedTrait = (1 << 6),
    NSFontMonoSpaceTrait = (1 << 10),
    NSFontVerticalTrait = (1 << 11),
    NSFontUIOptimizedTrait = (1 << 12),
};

APPKIT_EXPORT NSString *const NSFontSymbolicTrait;
APPKIT_EXPORT NSString *const NSFontWeightTrait;

typedef CGFloat NSFontWeight NS_TYPED_EXTENSIBLE_ENUM NS_SWIFT_NAME(NSFont.Weight);
APPKIT_EXPORT const NSFontWeight NSFontWeightUltraLight NS_SWIFT_NAME(NSFont.Weight.ultraLight);
APPKIT_EXPORT const NSFontWeight NSFontWeightThin NS_SWIFT_NAME(NSFont.Weight.thin);
APPKIT_EXPORT const NSFontWeight NSFontWeightLight NS_SWIFT_NAME(NSFont.Weight.light);
APPKIT_EXPORT const NSFontWeight NSFontWeightRegular NS_SWIFT_NAME(NSFont.Weight.regular);
APPKIT_EXPORT const NSFontWeight NSFontWeightMedium NS_SWIFT_NAME(NSFont.Weight.medium);
APPKIT_EXPORT const NSFontWeight NSFontWeightSemibold NS_SWIFT_NAME(NSFont.Weight.semibold);
APPKIT_EXPORT const NSFontWeight NSFontWeightBold NS_SWIFT_NAME(NSFont.Weight.bold);
APPKIT_EXPORT const NSFontWeight NSFontWeightHeavy NS_SWIFT_NAME(NSFont.Weight.heavy);
APPKIT_EXPORT const NSFontWeight NSFontWeightBlack NS_SWIFT_NAME(NSFont.Weight.black);

APPKIT_EXPORT NSString *const NSFontSetChangedNotification;
APPKIT_EXPORT NSString *const NSAntialiasThresholdChangedNotification;
APPKIT_EXPORT NSString *const NSFontWidthTrait;
APPKIT_EXPORT NSString *const NSFontSlantTrait;

@interface NSFontDescriptor : NSObject <NSCopying> {
    NSDictionary *_attributes;
}

- (instancetype)initWithFontAttributes:(NSDictionary *)attributes;

+ fontDescriptorWithFontAttributes:(NSDictionary *)attributes;
+ fontDescriptorWithName:(NSString *)name matrix:(NSAffineTransform *)matrix;
+ fontDescriptorWithName:(NSString *)name size:(CGFloat)pointSize;

- (NSDictionary *)fontAttributes;

- objectForKey:(NSString *)attributeKey;

- (CGFloat)pointSize;
- (NSAffineTransform *)matrix;
- (NSFontSymbolicTraits)symbolicTraits;

- (NSFontDescriptor *)fontDescriptorByAddingAttributes:(NSDictionary *)attributes;
- (NSFontDescriptor *)fontDescriptorWithFace:(NSString *)face;
- (NSFontDescriptor *)fontDescriptorWithFamily:(NSString *)family;
- (NSFontDescriptor *)fontDescriptorWithMatrix:(NSAffineTransform *)matrix;
- (NSFontDescriptor *)fontDescriptorWithSize:(CGFloat)pointSize;
- (NSFontDescriptor *)fontDescriptorWithSymbolicTraits:(NSFontSymbolicTraits)traits;

- (NSArray *)matchingFontDescriptorsWithMandatoryKeys:(NSSet *)keys;
- (NSFontDescriptor *)matchingFontDescriptorWithMandatoryKeys:(NSSet *)keys;

@end


NS_ASSUME_NONNULL_END
