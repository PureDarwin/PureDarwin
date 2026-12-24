/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSGraphics.h>
#import <AppKit/NSBitmapImageRep.h>

@class NSImageRep;

NS_ASSUME_NONNULL_BEGIN


typedef enum : NSUInteger {
    NSImageCacheDefault,
    NSImageCacheAlways,
    NSImageCacheBySize,
    NSImageCacheNever,
} NSImageCacheMode;

typedef NSString *NSImageName NS_TYPED_EXTENSIBLE_ENUM NS_SWIFT_NAME(NSImage.Name);

APPKIT_EXPORT NSString *const NSImageNameMultipleDocuments;
APPKIT_EXPORT NSString *const NSImageNameTrashEmpty;
APPKIT_EXPORT NSString *const NSImageNameTrashFull;
APPKIT_EXPORT NSString *const NSImageNameFolder;
APPKIT_EXPORT NSString *const NSImageNameActionTemplate;
APPKIT_EXPORT NSString *const NSImageNameAddTemplate;
APPKIT_EXPORT NSString *const NSImageNameGoLeftTemplate;
APPKIT_EXPORT NSString *const NSImageNameGoRightTemplate;
APPKIT_EXPORT NSString *const NSImageNameRefreshTemplate;
APPKIT_EXPORT NSString *const NSImageNameRemoveTemplate;
APPKIT_EXPORT NSString *const NSImageNameStatusAvailable;
APPKIT_EXPORT NSString *const NSImageNameStatusUnavailable;
APPKIT_EXPORT NSString *const NSImageNameStopProgressTemplate;
APPKIT_EXPORT NSString *const NSImageNameStopProgressFreestandingTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarBookmarksTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarGoBackTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarGoDownTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarGoForwardTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarGoUpTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSearchTemplate;
APPKIT_EXPORT NSString *const NSImageNameGoBackTemplate;
APPKIT_EXPORT NSString *const NSImageNameGoForwardTemplate;
APPKIT_EXPORT NSString *const NSImageNameLockLockedTemplate;
APPKIT_EXPORT NSString *const NSImageNameLockUnlockedTemplate;
APPKIT_EXPORT NSString *const NSImageNameMenuMixedStateTemplate;
APPKIT_EXPORT NSString *const NSImageNameIChatTheaterTemplate;
APPKIT_EXPORT NSString *const NSImageNameQuickLookTemplate;
APPKIT_EXPORT NSString *const NSImageNameShareTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRotateLeftTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRotateRightTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextBoldTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextItalicTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextUnderlineTemplate;
APPKIT_EXPORT NSString *const NSImageNameInfo;
APPKIT_EXPORT NSString *const NSImageNameAdvanced;
APPKIT_EXPORT NSString *const NSImageNamePreferencesGeneral;
APPKIT_EXPORT NSString *const NSImageNameFollowLinkFreestandingTemplate;
APPKIT_EXPORT NSString *const NSImageNameAudioOutputVolumeHighTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarDeleteTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarPauseTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRecordStopTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRefreshTemplate;
APPKIT_EXPORT NSString *const NSImageNamePlayTemplate;
APPKIT_EXPORT NSString *const NSImageNamePauseTemplate;
APPKIT_EXPORT NSString *const NSImageNameBluetoothTemplate;
APPKIT_EXPORT NSString *const NSImageNameBonjour;
APPKIT_EXPORT NSString *const NSImageNameBookmarksTemplate;
APPKIT_EXPORT NSString *const NSImageNameColorPanel;
APPKIT_EXPORT NSString *const NSImageNameColumnViewTemplate;
APPKIT_EXPORT NSString *const NSImageNameEnterFullScreenTemplate;
APPKIT_EXPORT NSString *const NSImageNameEveryone;
APPKIT_EXPORT NSString *const NSImageNameExitFullScreenTemplate;
APPKIT_EXPORT NSString *const NSImageNameFlowViewTemplate;
APPKIT_EXPORT NSString *const NSImageNameFolderBurnable;
APPKIT_EXPORT NSString *const NSImageNameFolderSmart;
APPKIT_EXPORT NSString *const NSImageNameFontPanel;
APPKIT_EXPORT NSString *const NSImageNameHomeTemplate;
APPKIT_EXPORT NSString *const NSImageNameiChatTheaterTemplate;
APPKIT_EXPORT NSString *const NSImageNameIconViewTemplate;
APPKIT_EXPORT NSString *const NSImageNameInvalidDataFreestandingTemplate;
APPKIT_EXPORT NSString *const NSImageNameLeftFacingTriangleTemplate;
APPKIT_EXPORT NSString *const NSImageNameListViewTemplate;
APPKIT_EXPORT NSString *const NSImageNameMenuOnStateTemplate;
APPKIT_EXPORT NSString *const NSImageNameMobileMe;
APPKIT_EXPORT NSString *const NSImageNamePathTemplate;
APPKIT_EXPORT NSString *const NSImageNameRefreshFreestandingTemplate;
APPKIT_EXPORT NSString *const NSImageNameRevealFreestandingTemplate;
APPKIT_EXPORT NSString *const NSImageNameRightFacingTriangleTemplate;
APPKIT_EXPORT NSString *const NSImageNameSlideshowTemplate;
APPKIT_EXPORT NSString *const NSImageNameSmartBadgeTemplate;
APPKIT_EXPORT NSString *const NSImageNameStatusNone;
APPKIT_EXPORT NSString *const NSImageNameStatusPartiallyAvailable;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAddDetailTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAddTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAlarmTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioInputMuteTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioInputTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioOutputMuteTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioOutputVolumeHighTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioOutputVolumeLowTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioOutputVolumeMediumTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarAudioOutputVolumeOffTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarColorPickerFill;
APPKIT_EXPORT NSString *const NSImageNameTouchBarColorPickerFont;
APPKIT_EXPORT NSString *const NSImageNameTouchBarColorPickerStroke;
APPKIT_EXPORT NSString *const NSImageNameTouchBarCommunicationAudioTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarCommunicationVideoTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarComposeTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarDownloadTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarEnterFullScreenTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarExitFullScreenTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarFastForwardTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarFolderCopyToTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarFolderMoveToTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarFolderTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarGetInfoTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarHistoryTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarIconViewTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarListViewTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarMailTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarNewFolderTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarNewMessageTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarOpenInBrowserTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarPlayPauseTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarPlayTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarPlayheadTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarQuickLookTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRecordStartTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRemoveTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarRewindTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarShareTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSidebarTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipAhead15SecondsTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipAhead30SecondsTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipAheadTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipBack15SecondsTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipBack30SecondsTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipBackTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipToEndTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSkipToStartTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarSlideshowTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTagIconTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextBoxTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextCenterAlignTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextJustifiedAlignTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextLeftAlignTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextListTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextRightAlignTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarTextStrikethroughTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarUserAddTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarUserGroupTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarUserTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarVolumeDownTemplate;
APPKIT_EXPORT NSString *const NSImageNameTouchBarVolumeUpTemplate;
APPKIT_EXPORT NSString *const NSImageNameUserAccounts;
APPKIT_EXPORT NSString *const NSImageNameUserGroup;
APPKIT_EXPORT NSString *const NSImageNameUserGuest;
APPKIT_EXPORT NSString *const NSImageNameComputer;
APPKIT_EXPORT NSString *const NSImageNameNetwork;
APPKIT_EXPORT NSString *const NSImageNameUser;
APPKIT_EXPORT NSString *const NSImageNameCaution;
APPKIT_EXPORT NSString *const NSImageNameApplicationIcon;

@interface NSImage : NSObject <NSCopying, NSCoding> {
    NSString *_name;
    NSSize _size;
    NSColor *_backgroundColor;
    NSMutableArray *_representations;
    id _delegate;
    BOOL _isFlipped;
    BOOL _isTemplate;
    BOOL _scalesWhenResized;
    BOOL _matchesOnMultipleResolution;
    BOOL _usesEPSOnResolutionMismatch;
    BOOL _prefersColorMatch;
    BOOL _isCachedSeparately;
    BOOL _cacheDepthMatchesImageDepth;
    BOOL _isDataRetained;
    BOOL _cacheIsValid;
    NSImageCacheMode _cacheMode;
}

+ (NSArray *)imageFileTypes;
+ (NSArray *)imageUnfilteredFileTypes;
+ (NSArray *)imagePasteboardTypes;
+ (NSArray *)imageUnfilteredPasteboardTypes;

+ (BOOL)canInitWithPasteboard:(NSPasteboard *)pasteboard;

+ (nullable instancetype)imageNamed:(NSImageName)name NS_SWIFT_NAME(init(named:));

- (instancetype)initWithSize:(NSSize)size;
- (nullable instancetype)initWithData:(NSData *)data;
- (nullable instancetype)initWithContentsOfFile:(NSString *)path;
- (nullable instancetype)initWithContentsOfURL:(NSURL *)url;
- (instancetype)initWithCGImage:(CGImageRef)cgImage size:(NSSize)size;

- (nullable instancetype)initWithPasteboard:(NSPasteboard *)pasteboard;
- (nullable instancetype)initByReferencingFile:(NSString *)path;
- (instancetype)initByReferencingURL:(NSURL *)url;

- (nullable NSString *)name;
- (NSSize)size;
- (NSColor *)backgroundColor;
- (BOOL)isFlipped;
- (BOOL)isTemplate;
- (BOOL)scalesWhenResized;
- (BOOL)matchesOnMultipleResolution;
- (BOOL)usesEPSOnResolutionMismatch;
- (BOOL)prefersColorMatch;
- (NSImageCacheMode)cacheMode;
- (BOOL)isCachedSeparately;
- (BOOL)cacheDepthMatchesImageDepth;
- (BOOL)isDataRetained;
- delegate;

- (BOOL)setName:(NSString *)value;
- (void)setSize:(NSSize)value;
- (void)setBackgroundColor:(NSColor *)value;
- (void)setFlipped:(BOOL)value;
- (void)setTemplate:(BOOL)value;
- (void)setScalesWhenResized:(BOOL)value;
- (void)setMatchesOnMultipleResolution:(BOOL)value;
- (void)setUsesEPSOnResolutionMismatch:(BOOL)value;
- (void)setPrefersColorMatch:(BOOL)value;
- (void)setCacheMode:(NSImageCacheMode)value;
- (void)setCachedSeparately:(BOOL)value;
- (void)setCacheDepthMatchesImageDepth:(BOOL)value;
- (void)setDataRetained:(BOOL)value;
- (void)setDelegate:(id)delegate;

- (BOOL)isValid;

- (NSArray *)representations;
- (void)addRepresentation:(NSImageRep *)representation;
- (void)addRepresentations:(NSArray *)array;
- (void)removeRepresentation:(NSImageRep *)representation;
- (NSImageRep *)bestRepresentationForDevice:(NSDictionary *)device;

- (void)recache;
- (void)cancelIncrementalLoad;

- (nullable NSData *)TIFFRepresentation;
- (NSData *)TIFFRepresentationUsingCompression:(NSTIFFCompression)compression factor:(float)factor;

- (void)lockFocus;
- (void)lockFocusOnRepresentation:(NSImageRep *)representation;
- (void)lockFocusFlipped:(BOOL)flipped;
- (void)unlockFocus;

- (BOOL)drawRepresentation:(NSImageRep *)representation inRect:(NSRect)rect;

- (void)compositeToPoint:(NSPoint)point fromRect:(NSRect)rect operation:(NSCompositingOperation)operation;
- (void)compositeToPoint:(NSPoint)point fromRect:(NSRect)rect operation:(NSCompositingOperation)operation fraction:(CGFloat)fraction;

- (void)compositeToPoint:(NSPoint)point operation:(NSCompositingOperation)operation;
- (void)compositeToPoint:(NSPoint)point operation:(NSCompositingOperation)operation fraction:(CGFloat)fraction;

- (void)dissolveToPoint:(NSPoint)point fraction:(CGFloat)fraction;
- (void)dissolveToPoint:(NSPoint)point fromRect:(NSRect)rect fraction:(CGFloat)fraction;

- (void)drawAtPoint:(NSPoint)point fromRect:(NSRect)source operation:(NSCompositingOperation)operation fraction:(CGFloat)fraction;
- (void)drawInRect:(NSRect)rect fromRect:(NSRect)source operation:(NSCompositingOperation)operation fraction:(CGFloat)fraction;
- (void)drawInRect:(NSRect)rect fromRect:(NSRect)source operation:(NSCompositingOperation)operation fraction:(CGFloat)fraction respectFlipped:(BOOL)respectFlipped hints:(NSDictionary *)hints;
- (void)drawInRect:(NSRect)rect;

@end

@interface NSBundle (NSImage)
- (NSString *)pathForImageResource:(NSString *)name;
@end


NS_ASSUME_NONNULL_END
