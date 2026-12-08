// NSStockAppAdditions.m - names stock macOS apps (TextEdit, Grapher) link that the rest of this AppKit lacks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import <AppKit/NSRichTextReader.h>
#import <AppKit/PDAssetCatalog.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// document attributes and reading options, as NSDocumentTypeDocumentAttribute spells its value
NSString *const NSAuthorDocumentAttribute = @"Author";
NSString *const NSBottomMarginDocumentAttribute = @"BottomMargin";
NSString *const NSCharacterEncodingDocumentAttribute = @"CharacterEncoding";
NSString *const NSCocoaVersionDocumentAttribute = @"CocoaRTFVersion";
NSString *const NSCommentDocumentAttribute = @"Comment";
NSString *const NSCompanyDocumentAttribute = @"Company";
NSString *const NSConvertedDocumentAttribute = @"Converted";
NSString *const NSCopyrightDocumentAttribute = @"Copyright";
NSString *const NSExcludedElementsDocumentAttribute = @"ExcludedElements";
NSString *const NSHyphenationFactorDocumentAttribute = @"HyphenationFactor";
NSString *const NSKeywordsDocumentAttribute = @"Keywords";
NSString *const NSLeftMarginDocumentAttribute = @"LeftMargin";
NSString *const NSPaperSizeDocumentAttribute = @"PaperSize";
NSString *const NSPrefixSpacesDocumentAttribute = @"PrefixSpaces";
NSString *const NSReadOnlyDocumentAttribute = @"ReadOnly";
NSString *const NSRightMarginDocumentAttribute = @"RightMargin";
NSString *const NSSubjectDocumentAttribute = @"Subject";
NSString *const NSTitleDocumentAttribute = @"Title";
NSString *const NSTopMarginDocumentAttribute = @"TopMargin";
NSString *const NSUsesScreenFontsDocumentAttribute = @"UsesScreenFonts";
NSString *const NSViewModeDocumentAttribute = @"ViewMode";
NSString *const NSViewSizeDocumentAttribute = @"ViewSize";
NSString *const NSViewZoomDocumentAttribute = @"ViewZoom";
NSString *const NSBaseURLDocumentOption = @"BaseURL";

// the document types beside plain, RTF, RTFD and HTML, readable by name only
NSString *const NSDocFormatTextDocumentType = @"NSDocFormat";
NSString *const NSMacSimpleTextDocumentType = @"NSMacSimpleText";
NSString *const NSOfficeOpenXMLTextDocumentType = @"NSOfficeOpenXML";
NSString *const NSOpenDocumentTextDocumentType = @"NSOpenDocument";
NSString *const NSWebArchiveTextDocumentType = @"NSWebArchive";
NSString *const NSWordMLTextDocumentType = @"NSWordML";

// TextKit 2 names. The classes are here so apps that check for them link, TextKit 1 does the layout
NSString *const NSTextContentStorageUnsupportedAttributeAddedNotification = @"NSTextContentStorageUnsupportedAttributeAddedNotification";
NSString *const NSTextLayoutSectionOrientation = @"NSTextLayoutSectionOrientation";
NSString *const NSTextLayoutSectionRange = @"NSTextLayoutSectionRange";
NSString *const NSTextLayoutSectionsAttribute = @"NSTextLayoutSectionsAttribute";

@interface NSTextRange : NSObject
@end
@implementation NSTextRange
@end

@class NSTextContentStorage;

// a TextKit 2 layout manager is a TextKit 1 one underneath: once it has both its container and the content
// storage's text storage, a layout manager joins the two and the text view lays out through it
@interface NSTextLayoutManager : NSObject {
	NSTextContainer *_textContainer;
	NSTextStorage *_textStorage;
	NSLayoutManager *_layoutManager;
	NSTextContentStorage *_contentManager;
}
- (void)_pdSetTextStorage:(NSTextStorage *)storage contentManager:(NSTextContentStorage *)manager;
@end

@implementation NSTextLayoutManager
- (void)dealloc {
	[_textContainer release];
	[_textStorage release];
	[_layoutManager release];
	[super dealloc];
}

// PD_TEXTKIT_TRACE: how an app wires TextKit 2, to stderr
static void pdTextKitTrace(NSString *format, ...) {
	if (getenv("PD_TEXTKIT_TRACE") == NULL)
		return;
	va_list args;
	va_start(args, format);
	NSString *line = [[[NSString alloc] initWithFormat:format arguments:args] autorelease];
	va_end(args);
	fprintf(stderr, "PD-TEXTKIT %s\n", [line UTF8String]);
}

- (void)_pdConnect {
	pdTextKitTrace(@"%p connect container %p (view %p) storage %p length %lu", self, _textContainer, [_textContainer textView], _textStorage, (unsigned long)[_textStorage length]);
	if (_textContainer == nil || _textStorage == nil || _layoutManager != nil)
		return;
	_layoutManager = [[NSLayoutManager alloc] init];
	[_layoutManager addTextContainer:_textContainer];
	[_textStorage addLayoutManager:_layoutManager];
}

- (NSTextContainer *)textContainer { return _textContainer; }
- (void)setTextContainer:(NSTextContainer *)container {
	[_textContainer release];
	_textContainer = [container retain];
	[self _pdConnect];
}

- (void)_pdSetTextStorage:(NSTextStorage *)storage contentManager:(NSTextContentStorage *)manager {
	// a new storage takes the layout manager with it, so the text view shows the text the app put there
	if (_layoutManager != nil && storage != _textStorage) {
		[_layoutManager retain];
		[_textStorage removeLayoutManager:_layoutManager];
		[storage addLayoutManager:_layoutManager];
		[_layoutManager release];
	}
	[_textStorage release];
	_textStorage = [storage retain];
	_contentManager = manager;
	[self _pdConnect];
}

- (NSTextContentStorage *)textContentManager { return _contentManager; }
@end

@interface NSTextContentStorage : NSObject {
	NSTextStorage *_textStorage;
	NSMutableArray *_textLayoutManagers;
}
@end

@implementation NSTextContentStorage
- (instancetype)init {
	if ((self = [super init]) != nil) {
		_textStorage = [[NSTextStorage alloc] init];
		_textLayoutManagers = [[NSMutableArray alloc] init];
	}
	return self;
}

- (void)dealloc {
	[_textStorage release];
	[_textLayoutManagers release];
	[super dealloc];
}

- (NSTextStorage *)textStorage { return _textStorage; }
- (void)setTextStorage:(NSTextStorage *)storage {
	pdTextKitTrace(@"%p content storage takes text storage %p length %lu", self, storage, (unsigned long)[storage length]);
	[_textStorage release];
	_textStorage = [storage retain];
	for (NSTextLayoutManager *manager in _textLayoutManagers)
		[manager _pdSetTextStorage:storage contentManager:self];
}

- (NSArray *)textLayoutManagers { return _textLayoutManagers; }
- (void)addTextLayoutManager:(NSTextLayoutManager *)manager {
	[_textLayoutManagers addObject:manager];
	[manager _pdSetTextStorage:_textStorage contentManager:self];
}
- (void)removeTextLayoutManager:(NSTextLayoutManager *)manager { [_textLayoutManagers removeObject:manager]; }

- (void)performEditingTransactionUsingBlock:(void (^)(void))transaction {
	// the transaction can swap the text storage, the one begun is the one ended
	NSTextStorage *storage = [_textStorage retain];

	[storage beginEditing];
	transaction();
	[storage endEditing];
	[storage release];
}
@end

// Grapher
NSString *const NSImageNamePlayTemplate = @"NSPlayTemplate";
NSString *const NSImageNamePauseTemplate = @"NSPauseTemplate";
NSString *const NSMenuDidSendActionNotification = @"NSMenuDidSendActionNotification";
NSString *const NSMenuDidChangeItemNotification = @"NSMenuDidChangeItemNotification";
NSString *const NSPrintScalingFactor = @"NSScalingFactor";
NSString *const NSShowSystemInfoPanel = @"NSShowSystemInfoPanel";

// the Swift spellings of NSRectFillUsingOperation and NSFrameRectWithWidthUsingOperation on CGRect, with the
// rect as Swift passes self: last, as four doubles
__attribute__((swiftcall)) void PDRectFillUsing(NSCompositingOperation op, CGRect rect)
	__asm__("_$sSo6CGRectV6AppKitE4fill5usingySo22NSCompositingOperationV_tF");
__attribute__((swiftcall)) void PDRectFillUsing(NSCompositingOperation op, CGRect rect) {
	NSRectFillUsingOperation(rect, op);
}

__attribute__((swiftcall)) void PDRectFrameWithWidthUsing(CGFloat width, NSCompositingOperation op, CGRect rect)
	__asm__("_$sSo6CGRectV6AppKitE5frame9withWidth5usingy12CoreGraphics7CGFloatV_So22NSCompositingOperationVtF");
__attribute__((swiftcall)) void PDRectFrameWithWidthUsing(CGFloat width, NSCompositingOperation op, CGRect rect) {
	NSFrameRectWithWidthUsingOperation(rect, width, op);
}

// the icon of a file wrapper, which Foundation's NSFileWrapper leaves to AppKit
@implementation NSFileWrapper (NSFileWrapperExtensions)
- (NSImage *)icon { return nil; }
- (void)setIcon:(NSImage *)icon { }
@end

// Stickies: a nib object, the controller of the font panel effects controls. Nothing here sets effects
@interface NSFontEffectsBox : NSObject
@end
@implementation NSFontEffectsBox
@end

// named colors come from the bundle's asset catalog, the main bundle's when none is given
@implementation NSColor (PDNamedColors)
+ (NSColor *)colorNamed:(NSString *)name bundle:(NSBundle *)bundle { return PDAssetCatalogColorNamed(bundle, name); }
+ (NSColor *)colorNamed:(NSString *)name { return PDAssetCatalogColorNamed(nil, name); }
@end

// smart insert and delete (the spaces around a pasted word) is not done, the flag is kept for the app
@implementation NSTextView (PDSmartInsertDelete)
- (BOOL)smartInsertDeleteEnabled { return NO; }
- (void)setSmartInsertDeleteEnabled:(BOOL)flag { }
@end

// reading a document into a text storage: RTF through the RTF reader, anything else as UTF-8 text (other encodings
// when the options name one). The type comes from the options, else from the RTF header
@implementation NSMutableAttributedString (PDDocumentReading)
- (BOOL)readFromData:(NSData *)data options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error {
	NSString *type = [options objectForKey:NSDocumentTypeDocumentOption];
	NSAttributedString *text = nil;

	if (type == nil)
		type = ([data length] >= 5 && memcmp([data bytes], "{\\rtf", 5) == 0) ? NSRTFTextDocumentType : NSPlainTextDocumentType;
	if ([type isEqualToString:NSRTFTextDocumentType])
		text = [NSRichTextReader attributedStringWithData:data];
	else {
		NSNumber *encoding = [options objectForKey:NSCharacterEncodingDocumentOption];
		NSString *string = [[[NSString alloc] initWithData:data encoding:encoding ? [encoding unsignedIntegerValue] : NSUTF8StringEncoding] autorelease];
		if (string != nil)
			text = [[[NSAttributedString alloc] initWithString:string] autorelease];
	}
	if (text == nil) {
		if (error != NULL)
			*error = [NSError errorWithDomain:NSCocoaErrorDomain code:259 userInfo:nil];
		return NO;
	}
	[self setAttributedString:text];
	if (attributes != NULL)
		*attributes = [NSDictionary dictionaryWithObject:type forKey:NSDocumentTypeDocumentAttribute];
	return YES;
}

- (BOOL)readFromURL:(NSURL *)url options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error {
	NSData *data = [NSData dataWithContentsOfURL:url options:0 error:error];
	if (data == nil)
		return NO;
	return [self readFromData:data options:options documentAttributes:attributes error:error];
}
@end

// text view settings this AppKit has no behaviour for: substitutions, data detection, the find bar
@implementation NSTextView (PDStockAppSettings)
- (void)setUsesAdaptiveColorMappingForDarkAppearance:(BOOL)flag { }
- (void)setUsesFindBar:(BOOL)flag { }
- (BOOL)usesFindBar { return NO; }
- (void)setIncrementalSearchingEnabled:(BOOL)flag { }
- (void)setAllowsDocumentBackgroundColorChange:(BOOL)flag { }
- (void)setAutomaticLinkDetectionEnabled:(BOOL)flag { }
- (void)setAutomaticDataDetectionEnabled:(BOOL)flag { }
- (void)setAutomaticTextReplacementEnabled:(BOOL)flag { }
- (void)setAutomaticQuoteSubstitutionEnabled:(BOOL)flag { }
- (void)setAutomaticDashSubstitutionEnabled:(BOOL)flag { }
- (void)setAutomaticSpellingCorrectionEnabled:(BOOL)flag { }
- (void)setAutomaticTextCompletionEnabled:(BOOL)flag { }
@end

@implementation NSLayoutManager (PDNonContiguousLayout)
- (void)setAllowsNonContiguousLayout:(BOOL)flag { }
- (BOOL)allowsNonContiguousLayout { return NO; }
@end

@implementation NSMutableParagraphStyle (PDTabStops)
- (void)addTabStop:(NSTextTab *)tab {
	[self setTabStops:[[self tabStops] arrayByAddingObject:tab]];
}
@end

@implementation NSParagraphStyle (PDWritingDirection)
+ (NSWritingDirection)defaultWritingDirectionForLanguage:(NSString *)language { return NSWritingDirectionLeftToRight; }
@end

// magnification is not drawn, the scroll view keeps the factor for the app
@implementation NSScrollView (PDMagnification)
- (void)setAllowsMagnification:(BOOL)flag { }
- (BOOL)allowsMagnification { return NO; }
- (void)setMaxMagnification:(CGFloat)value { }
- (void)setMinMagnification:(CGFloat)value { }
- (CGFloat)magnification { return 1.0; }
- (void)setMagnification:(CGFloat)value { }
@end

@implementation NSTextView (PDGrammarChecking)
- (void)setGrammarCheckingEnabled:(BOOL)flag { }
- (BOOL)isGrammarCheckingEnabled { return NO; }
@end

// vertical text is not laid out, the orientation stays horizontal
@implementation NSTextView (PDLayoutOrientation)
- (void)setLayoutOrientation:(NSInteger)orientation { }
- (NSInteger)layoutOrientation { return 0; }
@end

// the scroller class forms of the size calculations: a scroller class means that scroller is shown, the control
// size and style do not change its width here
@implementation NSScrollView (PDScrollerClassSizes)
+ (NSSize)frameSizeForContentSize:(NSSize)size horizontalScrollerClass:(Class)horizontal verticalScrollerClass:(Class)vertical borderType:(NSBorderType)border controlSize:(NSControlSize)controlSize scrollerStyle:(NSInteger)style {
	return [self frameSizeForContentSize:size hasHorizontalScroller:horizontal != Nil hasVerticalScroller:vertical != Nil borderType:border];
}

+ (NSSize)contentSizeForFrameSize:(NSSize)size horizontalScrollerClass:(Class)horizontal verticalScrollerClass:(Class)vertical borderType:(NSBorderType)border controlSize:(NSControlSize)controlSize scrollerStyle:(NSInteger)style {
	return [self contentSizeForFrameSize:size hasHorizontalScroller:horizontal != Nil hasVerticalScroller:vertical != Nil borderType:border];
}
@end

@implementation NSTextView (PDInspectorBar)
- (void)setUsesInspectorBar:(BOOL)flag { }
- (BOOL)usesInspectorBar { return NO; }
@end
