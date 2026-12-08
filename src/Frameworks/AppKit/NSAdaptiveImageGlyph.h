// NSAdaptiveImageGlyph.h - an inline image that sits in text like a character, drawn here as its attachment character
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>
#import <AppKit/AppKitExport.h>

APPKIT_EXPORT NSString *const NSAdaptiveImageGlyphAttributeName;

@interface NSAdaptiveImageGlyph : NSObject <NSCopying, NSSecureCoding> {
    NSData *_imageContent;
    NSString *_contentIdentifier;
    NSString *_contentDescription;
}
- (instancetype)initWithImageContent:(NSData *)imageContent;
@property (readonly, copy) NSData *imageContent;
@property (readonly, copy) NSString *contentIdentifier;
@property (readonly, copy) NSString *contentDescription;
@property (class, readonly, copy) NSString *contentType;
@end

@interface NSAttributedString (NSAdaptiveImageGlyph)
+ (instancetype)attributedStringWithAdaptiveImageGlyph:(NSAdaptiveImageGlyph *)glyph attributes:(NSDictionary *)attributes;
@end
