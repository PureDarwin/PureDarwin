// NSAdaptiveImageGlyph.m - an inline image that sits in text like a character, drawn here as its attachment character
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/NSAdaptiveImageGlyph.h>

NSString *const NSAdaptiveImageGlyphAttributeName = @"CTAdaptiveImageProvider";

@implementation NSAdaptiveImageGlyph

+ (NSString *)contentType
{
    return @"public.heic";
}

+ (BOOL)supportsSecureCoding { return YES; }

- (instancetype)initWithImageContent:(NSData *)imageContent
{
    if ((self = [super init])) {
        _imageContent = [imageContent copy];
        _contentIdentifier = [[[NSUUID UUID] UUIDString] copy];
        _contentDescription = @"";
    }
    return self;
}

- (void)dealloc
{
    [_imageContent release];
    [_contentIdentifier release];
    [_contentDescription release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSData *)imageContent { return _imageContent; }
- (NSString *)contentIdentifier { return _contentIdentifier; }
- (NSString *)contentDescription { return _contentDescription; }

- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:_imageContent forKey:@"NS.imageContent"];
}

- (instancetype)initWithCoder:(NSCoder *)coder
{
    return [self initWithImageContent:[coder decodeObjectForKey:@"NS.imageContent"]];
}

@end

@implementation NSAttributedString (NSAdaptiveImageGlyph)

// one object replacement character carrying the glyph, as macOS builds it
+ (instancetype)attributedStringWithAdaptiveImageGlyph:(NSAdaptiveImageGlyph *)glyph attributes:(NSDictionary *)attributes
{
    NSMutableDictionary *all = [NSMutableDictionary dictionaryWithDictionary:attributes ?: @{}];
    unichar replacement = 0xFFFC;

    if (glyph != nil)
        [all setObject:glyph forKey:NSAdaptiveImageGlyphAttributeName];
    return [[[self alloc] initWithString:[NSString stringWithCharacters:&replacement length:1] attributes:all] autorelease];
}

@end
