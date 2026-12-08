// NSImageSymbolConfiguration.h - how a symbol image is drawn: size, weight, scale and colors
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <AppKit/AppKitExport.h>
#import <AppKit/NSFontDescriptor.h>

#import <Foundation/NSArray.h>
#import <AppKit/NSImage.h>

@class NSColor, NSString;

NS_ASSUME_NONNULL_BEGIN

typedef NSInteger NSImageSymbolScale;
enum {
    NSImageSymbolScaleSmall = 1,
    NSImageSymbolScaleMedium = 2,
    NSImageSymbolScaleLarge = 3,
};

// how a symbol image is drawn: size, weight, scale and colors
NS_SWIFT_NAME(NSImage.SymbolConfiguration)
@interface NSImageSymbolConfiguration : NSObject <NSCopying, NSSecureCoding>
+ (instancetype)configurationWithPointSize:(CGFloat)pointSize weight:(NSFontWeight)weight NS_SWIFT_NAME(init(pointSize:weight:));
+ (instancetype)configurationWithPointSize:(CGFloat)pointSize weight:(NSFontWeight)weight scale:(NSImageSymbolScale)scale;
+ (instancetype)configurationWithTextStyle:(NSString *)style;
+ (instancetype)configurationWithTextStyle:(NSString *)style scale:(NSImageSymbolScale)scale;
+ (instancetype)configurationWithScale:(NSImageSymbolScale)scale;
+ (instancetype)configurationWithHierarchicalColor:(NSColor *)hierarchicalColor;
+ (instancetype)configurationWithPaletteColors:(NSArray<NSColor *> *)paletteColors NS_SWIFT_NAME(init(paletteColors:));
+ (instancetype)configurationPreferringMulticolor;
+ (instancetype)configurationPreferringMonochrome;
+ (instancetype)configurationPreferringHierarchical;
- (NSImageSymbolConfiguration *)configurationByApplyingConfiguration:(NSImageSymbolConfiguration *)configuration NS_SWIFT_NAME(applying(_:));
@end

// symbol images by name: this system has no symbol set, so the lookup finds nothing and a configuration changes nothing
@interface NSImage (NSSymbols)
+ (nullable instancetype)imageWithSystemSymbolName:(NSString *)symbolName accessibilityDescription:(nullable NSString *)description NS_SWIFT_NAME(init(systemSymbolName:accessibilityDescription:));
- (nullable NSImage *)imageWithSymbolConfiguration:(NSImageSymbolConfiguration *)configuration NS_SWIFT_NAME(withSymbolConfiguration(_:));
@end

NS_ASSUME_NONNULL_END
