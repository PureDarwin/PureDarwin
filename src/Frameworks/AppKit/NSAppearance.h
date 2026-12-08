/*
 * NSAppearance.h - the light and dark looks a view, window or app draws with.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <Foundation/NSObject.h>
#import <AppKit/AppKitExport.h>

@class NSString, NSArray, NSBundle;

typedef NSString *NSAppearanceName NS_TYPED_EXTENSIBLE_ENUM NS_SWIFT_NAME(NSAppearance.Name);

APPKIT_EXPORT NSAppearanceName const NSAppearanceNameAqua NS_SWIFT_NAME(NSAppearance.Name.aqua);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameDarkAqua NS_SWIFT_NAME(NSAppearance.Name.darkAqua);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameVibrantLight NS_SWIFT_NAME(NSAppearance.Name.vibrantLight);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameVibrantDark NS_SWIFT_NAME(NSAppearance.Name.vibrantDark);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameAccessibilityHighContrastAqua NS_SWIFT_NAME(NSAppearance.Name.accessibilityHighContrastAqua);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameAccessibilityHighContrastDarkAqua NS_SWIFT_NAME(NSAppearance.Name.accessibilityHighContrastDarkAqua);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameAccessibilityHighContrastVibrantLight NS_SWIFT_NAME(NSAppearance.Name.accessibilityHighContrastVibrantLight);
APPKIT_EXPORT NSAppearanceName const NSAppearanceNameAccessibilityHighContrastVibrantDark NS_SWIFT_NAME(NSAppearance.Name.accessibilityHighContrastVibrantDark);

@interface NSAppearance : NSObject <NSCoding> {
    NSAppearanceName _name;
}

+ (nullable NSAppearance *)appearanceNamed:(NSAppearanceName)name NS_SWIFT_NAME(init(named:));
- (nullable instancetype)initWithAppearanceNamed:(NSAppearanceName)name bundle:(nullable NSBundle *)bundle NS_SWIFT_NAME(init(named:bundle:));

@property(readonly, copy) NSAppearanceName name;
@property(readonly) BOOL allowsVibrancy;

// the appearance drawing resolves system colours against
@property(class, readonly, strong) NSAppearance *currentDrawingAppearance;
+ (NSAppearance *)currentAppearance;
+ (void)setCurrentAppearance:(NSAppearance *)appearance;
- (void)performAsCurrentDrawingAppearance:(void (^)(void))block;

- (NSAppearanceName)bestMatchFromAppearancesWithNames:(NSArray *)appearances;

@end

@protocol NSAppearanceCustomization <NSObject>
@property(strong, nullable) NSAppearance *appearance;
@property(readonly, strong) NSAppearance *effectiveAppearance;
@end

@interface NSAppearance (PureDarwin)
// YES for the dark aqua and vibrant dark families
- (BOOL)_isDark;
@end
