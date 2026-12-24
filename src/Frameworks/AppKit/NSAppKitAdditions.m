// NSAppKitAdditions.m - AppKit names Chromium links that the rest of this AppKit lacks: the Emacs-style kill ring,
// window frame classes it subclasses, touch bar items and scrubbers with no touch bar to show them, and constants
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import <AppKit/NSThemeFrame.h>
#import <AppKit/NSTouchBar.h>
#import <CoreText/KTFont.h>
#import <objc/runtime.h>

NSString *const NSAccessibilityIdentifierAttribute = @"AXIdentifier";
NSString *const NSAccessibilitySearchCurrentElementKey = @"AXStartElement";
NSString *const NSAccessibilitySearchDirectionKey = @"AXDirection";
NSString *const NSAccessibilitySearchDirectionNext = @"AXDirectionNext";
NSString *const NSAccessibilitySearchDirectionPrevious = @"AXDirectionPrevious";
NSString *const NSAccessibilitySearchIdentifiersKey = @"AXSearchKey";
NSString *const NSAccessibilitySearchResultsLimitKey = @"AXResultsLimit";
NSString *const NSAccessibilitySearchTextKey = @"AXSearchText";
NSString *const NSApplicationLaunchIsDefaultLaunchKey = @"NSApplicationLaunchIsDefaultLaunchKey";
NSString *const NSTouchBarItemIdentifierCandidateList = @"NSTouchBarItemIdentifierCandidateList";
NSString *const NSTouchBarItemIdentifierCharacterPicker = @"NSTouchBarItemIdentifierCharacterPicker";
NSString *const NSWorkspaceSessionDidBecomeActiveNotification = @"NSWorkspaceSessionDidBecomeActiveNotification";
NSString *const NSWorkspaceSessionDidResignActiveNotification = @"NSWorkspaceSessionDidResignActiveNotification";
NSString *const NSWorkspaceDidDeactivateApplicationNotification = @"NSWorkspaceDidDeactivateApplicationNotification";
NSString *const NSWorkspaceApplicationKey = @"NSWorkspaceApplicationKey";
NSString *const NSAccessibilityLanguageAttribute = @"AXLanguage";
NSString *const NSImageHintUserInterfaceLayoutDirection = @"NSImageHintUserInterfaceLayoutDirection";
NSString *const NSFontCascadeListAttribute = @"NSCTFontCascadeListAttribute";

// the kill ring: text cut by kill commands, yanked back newest first; consecutive kills grow one entry
enum { kKillRingSize = 8 };
static NSMutableArray *sKillRing;
static BOOL sNewSequence = YES, sYanked;

void _NSInitializeKillRing(void)
{
    if (sKillRing == nil)
        sKillRing = [[NSMutableArray alloc] init];
}

void _NSNewKillRingSequence(void)
{
    sNewSequence = YES;
}

void _NSSetKillRingToYankedState(void)
{
    sYanked = YES;
}

void _NSAppendToKillRing(NSString *text)
{
    _NSInitializeKillRing();
    if (text == nil)
        return;
    if (sNewSequence || [sKillRing count] == 0) {
        [sKillRing insertObject:text atIndex:0];
        if ([sKillRing count] > kKillRingSize)
            [sKillRing removeLastObject];
    } else {
        [sKillRing replaceObjectAtIndex:0 withObject:[[sKillRing objectAtIndex:0] stringByAppendingString:text]];
    }
    sNewSequence = NO;
    sYanked = NO;
}

void _NSPrependToKillRing(NSString *text)
{
    _NSInitializeKillRing();
    if (text == nil)
        return;
    if (sNewSequence || [sKillRing count] == 0)
        [sKillRing insertObject:text atIndex:0];
    else
        [sKillRing replaceObjectAtIndex:0 withObject:[text stringByAppendingString:[sKillRing objectAtIndex:0]]];
    sNewSequence = NO;
    sYanked = NO;
}

NSString *_NSYankFromKillRing(void)
{
    _NSInitializeKillRing();
    return [sKillRing count] ? [sKillRing objectAtIndex:0] : @"";
}

// the frame of borderless windows, and the title bar buttons, as classes to subclass and test against
@interface NSNextStepFrame : NSThemeFrame
@end

@implementation NSNextStepFrame
@end

@interface _NSThemeWidget : NSButton
@end

@implementation _NSThemeWidget
@end

// no remote accessibility clients connect, tokens are empty
@interface NSAccessibilityRemoteUIElement : NSObject
@end

@implementation NSAccessibilityRemoteUIElement
+ (void)setRemoteUIApp:(BOOL)remote { }
+ (BOOL)isRemoteUIApp { return NO; }
+ (NSData *)remoteTokenForLocalUIElement:(id)element { return [NSData data]; }
+ (void)registerRemoteUIProcessIdentifier:(int)pid { }
- (instancetype)initWithRemoteToken:(NSData *)token { return [self init]; }
- (void)setWindowUIElement:(id)element { }
- (void)setTopLevelUIElement:(id)element { }
@end

@interface NSPreviewRepresentingActivityItem : NSObject
@end

@implementation NSPreviewRepresentingActivityItem
- (instancetype)initWithItem:(id)item title:(NSString *)title image:(NSImage *)image icon:(NSImage *)icon { return [self init]; }
- (instancetype)initWithItem:(id)item title:(NSString *)title imageProvider:(id)imageProvider iconProvider:(id)iconProvider
{
    return [self init];
}
@end

// touch bar items keep what they are given, nothing ever shows them
@interface NSGroupTouchBarItem : NSTouchBarItem
@end

@implementation NSGroupTouchBarItem
+ (instancetype)groupItemWithIdentifier:(NSString *)identifier items:(NSArray *)items
{
    return [[[self alloc] initWithIdentifier:identifier] autorelease];
}
- (NSTouchBar *)groupTouchBar { return nil; }
- (void)setGroupTouchBar:(NSTouchBar *)bar { }
@end

@interface NSCandidateListTouchBarItem : NSTouchBarItem
@end

@implementation NSCandidateListTouchBarItem
- (void)setCandidates:(NSArray *)candidates forSelectedRange:(NSRange)range inString:(NSString *)string { }
- (void)updateWithInsertionPointVisibility:(BOOL)visible { }
- (void)setDelegate:(id)delegate { }
- (void)setClient:(id)client { }
- (NSArray *)candidates { return @[]; }
@end

@interface NSColorPickerTouchBarItem : NSTouchBarItem
@end

@implementation NSColorPickerTouchBarItem
+ (instancetype)colorPickerWithIdentifier:(NSString *)identifier
{
    return [[[self alloc] initWithIdentifier:identifier] autorelease];
}
- (NSColor *)color { return [NSColor blackColor]; }
- (void)setColor:(NSColor *)color { }
- (void)setTarget:(id)target { }
- (void)setAction:(SEL)action { }
@end

@interface NSSliderTouchBarItem : NSTouchBarItem
@end

@implementation NSSliderTouchBarItem
- (NSSlider *)slider { return nil; }
- (void)setTarget:(id)target { }
- (void)setAction:(SEL)action { }
- (void)setLabel:(NSString *)label { }
@end

@interface NSScrubberSelectionStyle : NSObject
@end

@implementation NSScrubberSelectionStyle
+ (NSScrubberSelectionStyle *)outlineOverlayStyle { return [[[self alloc] init] autorelease]; }
+ (NSScrubberSelectionStyle *)roundedBackgroundStyle { return [[[self alloc] init] autorelease]; }
@end

@interface NSScrubber : NSView
@end

@implementation NSScrubber
- (void)setDataSource:(id)dataSource { }
- (void)setDelegate:(id)delegate { }
- (void)setScrubberLayout:(id)layout { }
- (void)setSelectionBackgroundStyle:(NSScrubberSelectionStyle *)style { }
- (void)setSelectionOverlayStyle:(NSScrubberSelectionStyle *)style { }
- (void)setMode:(NSInteger)mode { }
- (void)setShowsArrowButtons:(BOOL)shows { }
- (void)setSelectedIndex:(NSInteger)index { }
- (NSInteger)selectedIndex { return -1; }
- (void)registerClass:(Class)itemViewClass forItemIdentifier:(NSString *)identifier { }
- (id)makeItemWithIdentifier:(NSString *)identifier owner:(id)owner { return nil; }
- (void)reloadData { }
- (NSInteger)numberOfItems { return 0; }
- (void)scrollItemAtIndex:(NSInteger)index toAlignment:(NSInteger)alignment { }
@end

@interface NSScrubberItemView : NSView
@end

@implementation NSScrubberItemView
@end

@interface NSScrubberTextItemView : NSScrubberItemView
@end

@implementation NSScrubberTextItemView
- (NSTextField *)textField { return nil; }
- (NSString *)title { return nil; }
- (void)setTitle:(NSString *)title { }
@end

@interface NSScrubberImageItemView : NSScrubberItemView
@end

@implementation NSScrubberImageItemView
- (NSImageView *)imageView { return nil; }
- (NSImage *)image { return nil; }
- (void)setImage:(NSImage *)image { }
@end
NSString *const NSValueBinding = @"value";
NSString *const NSContentBinding = @"content";
NSString *const NSContentValuesBinding = @"contentValues";
NSString *const NSDocumentEditedBinding = @"documentEdited";
NSString *const NSEditableBinding = @"editable";
NSString *const NSEnabledBinding = @"enabled";
NSString *const NSHiddenBinding = @"hidden";
NSString *const NSImageBinding = @"image";
NSString *const NSSelectedIndexBinding = @"selectedIndex";
NSString *const NSSelectedTagBinding = @"selectedTag";
NSString *const NSSelectedValueBinding = @"selectedValue";
NSString *const NSSelectionIndexesBinding = @"selectionIndexes";
NSString *const NSTitleBinding = @"title";
NSString *const NSToolTipBinding = @"toolTip";
NSString *const NSAnimateBinding = @"animate";
NSString *const NSImageNameActionTemplate = @"NSActionTemplate";
NSString *const NSImageNameAddTemplate = @"NSAddTemplate";
NSString *const NSImageNameGoLeftTemplate = @"NSGoLeftTemplate";
NSString *const NSImageNameGoRightTemplate = @"NSGoRightTemplate";
NSString *const NSImageNameRefreshTemplate = @"NSRefreshTemplate";
NSString *const NSImageNameRemoveTemplate = @"NSRemoveTemplate";
NSString *const NSImageNameStatusAvailable = @"NSStatusAvailable";
NSString *const NSImageNameStatusUnavailable = @"NSStatusUnavailable";
NSString *const NSImageNameStopProgressTemplate = @"NSStopProgressTemplate";
NSString *const NSImageNameStopProgressFreestandingTemplate = @"NSStopProgressFreestandingTemplate";
NSString *const NSImageNameTouchBarBookmarksTemplate = @"NSTouchBarBookmarksTemplate";
NSString *const NSImageNameTouchBarGoBackTemplate = @"NSTouchBarGoBackTemplate";
NSString *const NSImageNameTouchBarGoDownTemplate = @"NSTouchBarGoDownTemplate";
NSString *const NSImageNameTouchBarGoForwardTemplate = @"NSTouchBarGoForwardTemplate";
NSString *const NSImageNameTouchBarGoUpTemplate = @"NSTouchBarGoUpTemplate";
NSString *const NSImageNameTouchBarSearchTemplate = @"NSTouchBarSearchTemplate";
NSString *const NSAccessibilityException = @"NSAccessibilityException";
NSString *const NSFontFeatureSelectorIdentifierKey = @"CTFeatureSelectorIdentifier";
NSString *const NSFontFeatureTypeIdentifierKey = @"CTFeatureTypeIdentifier";
NSString *const NSFontFeatureSettingsAttribute = @"NSCTFontFeatureSettingsAttribute";
NSString *const NSGlyphInfoAttributeName = @"NSGlyphInfo";
NSString *const NSWorkspaceDidWakeNotification = @"NSWorkspaceDidWakeNotification";
NSString *const NSWorkspaceWillSleepNotification = @"NSWorkspaceWillSleepNotification";
NSString *const NSWorkspaceDidRenameVolumeNotification = @"NSWorkspaceDidRenameVolumeNotification";
NSString *const NSWorkspaceVolumeLocalizedNameKey = @"NSWorkspaceVolumeLocalizedNameKey";
NSString *const NSWorkspaceVolumeURLKey = @"NSWorkspaceVolumeURLKey";
NSString *const NSWorkspaceVolumeOldLocalizedNameKey = @"NSWorkspaceVolumeOldLocalizedNameKey";
NSString *const NSWorkspaceVolumeOldURLKey = @"NSWorkspaceVolumeOldURLKey";
NSUInteger NSUnderlineByWordMask = NSUnderlineStyleByWord;
NSString *const NSWorkspaceLaunchConfigurationArguments = @"NSWorkspaceLaunchConfigurationArguments";
NSString *const NSWorkspaceLaunchConfigurationEnvironment = @"NSWorkspaceLaunchConfigurationEnvironment";
NSString *const NSWorkspaceLaunchConfigurationAppleEvent = @"NSWorkspaceLaunchConfigurationAppleEvent";
const CGFloat NSViewNoIntrinsicMetric = -1;

// the view's rectangle in screen coordinates, the frame the accessibility tree reports
NSRect NSAccessibilityFrameInView(NSView *parentView, NSRect frame)
{
    NSRect r = [parentView convertRect:frame toView:nil];

    return [parentView window] ? [[parentView window] convertRectToScreen:r] : r;
}

NSString *NSAccessibilityRoleDescriptionForUIElement(id element)
{
    return [element respondsToSelector:@selector(accessibilityRoleDescription)] ? [element accessibilityRoleDescription] : nil;
}

// each rectangle filled in its own color
void NSRectFillListWithColorsUsingOperation(const NSRect *rects, NSColor *const *colors, NSInteger count, NSCompositingOperation op)
{
    for (NSInteger i = 0; i < count; i++) {
        [colors[i] set];
        NSRectFillUsingOperation(rects[i], op);
    }
}

// a CoreText font is handed to code that expects an NSFont, which asks it for its names: all three are its PostScript name
@interface KTFont (NSFontNames)
- (NSString *)fontName;
- (NSString *)familyName;
- (NSString *)displayName;
@end

@implementation KTFont (NSFontNames)
- (NSString *)fontName { return [(NSString *)[self copyName] autorelease]; }
- (NSString *)familyName { return [self fontName]; }
- (NSString *)displayName { return [self fontName]; }

// whatever else NSFont answers is asked of an NSFont for the same face and size
- (id)forwardingTargetForSelector:(SEL)sel
{
    if ([NSFont instancesRespondToSelector:sel])
        return [NSFont fontWithName:[self fontName] size:[self pointSize]];
    return [super forwardingTargetForSelector:sel];
}
@end

// user key equivalents come from the Keyboard preferences, which are not read here: the flag is kept and has no effect
static BOOL sUsesUserKeyEquivalents = YES;

@implementation NSMenuItem (UserKeyEquivalents)
+ (void)setUsesUserKeyEquivalents:(BOOL)flag { sUsesUserKeyEquivalents = flag; }
+ (BOOL)usesUserKeyEquivalents { return sUsesUserKeyEquivalents; }
@end

// the full screen content size limits are kept on the window, full screen itself is not offered
static char sMinFullScreenKey, sMaxFullScreenKey;

@implementation NSWindow (FullScreenContentSize)
- (void)setMinFullScreenContentSize:(NSSize)size
{
    objc_setAssociatedObject(self, &sMinFullScreenKey, [NSValue valueWithSize:size], OBJC_ASSOCIATION_RETAIN);
}

- (NSSize)minFullScreenContentSize
{
    NSValue *v = objc_getAssociatedObject(self, &sMinFullScreenKey);

    return v ? [v sizeValue] : NSMakeSize(0, 0);
}

- (void)setMaxFullScreenContentSize:(NSSize)size
{
    objc_setAssociatedObject(self, &sMaxFullScreenKey, [NSValue valueWithSize:size], OBJC_ASSOCIATION_RETAIN);
}

- (NSSize)maxFullScreenContentSize
{
    NSValue *v = objc_getAssociatedObject(self, &sMaxFullScreenKey);

    return v ? [v sizeValue] : NSMakeSize(CGFLOAT_MAX, CGFLOAT_MAX);
}
@end

NSString *const NSAccessibilityMenuBarItemRole = @"AXMenuBarItem";
NSString *const NSFilesPromisePboardType = @"Apple files promise pasteboard type";
NSString *const NSPasteboardTypeFindPanelSearchOptions = @"com.apple.cocoa.pasteboard.find-panel-search-options";
NSString *const NSPrintMustCollate = @"NSMustCollate";
NSString *const NSPrintSelectionOnly = @"NSPrintSelectionOnly";
NSString *const NSVCardPboardType = @"Apple VCard pasteboard type";

// the legacy text input manager: no input methods are installed, so it never takes a key or a mouse event
@interface NSInputManager : NSObject
+ (NSInputManager *)currentInputManager;
- (BOOL)wantsToInterpretAllKeystrokes;
- (BOOL)wantsToHandleMouseEvents;
- (BOOL)handleMouseEvent:(NSEvent *)event;
- (void)markedTextAbandoned:(id)client;
- (void)markedTextSelectionChanged:(NSRange)newSel client:(id)client;
- (NSString *)localizedInputManagerName;
@end

@implementation NSInputManager
+ (NSInputManager *)currentInputManager
{
    static NSInputManager *m;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ m = [[NSInputManager alloc] init]; });
    return m;
}
- (BOOL)wantsToInterpretAllKeystrokes { return NO; }
- (BOOL)wantsToHandleMouseEvents { return NO; }
- (BOOL)handleMouseEvent:(NSEvent *)event { return NO; }
- (void)markedTextAbandoned:(id)client { }
- (void)markedTextSelectionChanged:(NSRange)newSel client:(id)client { }
- (NSString *)localizedInputManagerName { return nil; }
@end

// accessibility, binding, font style, image, scroll view, speech and sheet names other apps link
NSString *const NSAccessibilityAnnotationElement = @"AXAnnotationElement";
NSString *const NSAccessibilityAnnotationLabel = @"AXAnnotationLabel";
NSString *const NSAccessibilityAnnotationLocation = @"AXAnnotationLocation";
NSString *const NSAccessibilityAnnotationTextAttribute = @"AXAnnotationTextAttribute";
NSString *const NSAccessibilityAutocorrectedTextAttribute = @"AXAutocorrected";
NSString *const NSAccessibilityCustomTextAttribute = @"AXCustomContent";
NSString *const NSAccessibilityLanguageTextAttribute = @"AXLanguageText";
NSString *const NSAccessibilityListItemIndexTextAttribute = @"AXListItemIndex";
NSString *const NSAccessibilityListItemLevelTextAttribute = @"AXListItemLevel";
NSString *const NSAccessibilityListItemPrefixTextAttribute = @"AXListItemPrefix";
NSString *const NSAccessibilityTextAlignmentAttribute = @"AXTextAlignment";
NSString *const NSAccessibilityUIElementsKey = @"AXUIElementsKey";
NSString *const NSAllowsNullArgumentBindingOption = @"NSAllowsNullArgument";
NSString *const NSContentArrayBinding = @"contentArray";
NSString *const NSPredicateBinding = @"predicate";
NSString *const NSPredicateFormatBindingOption = @"NSPredicateFormat";
NSString *const NSValidatesImmediatelyBindingOption = @"NSValidatesImmediately";
NSString *const NSCollectionElementKindSectionFooter = @"UICollectionElementKindSectionFooter";
NSString *const NSCollectionElementKindSectionHeader = @"UICollectionElementKindSectionHeader";
NSString *const NSFontDescriptorSystemDesignDefault = @"NSCTFontUIFontDesignDefault";
NSString *const NSFontDescriptorSystemDesignMonospaced = @"NSCTFontUIFontDesignMonospaced";
NSString *const NSFontDescriptorSystemDesignRounded = @"NSCTFontUIFontDesignRounded";
NSString *const NSFontDescriptorSystemDesignSerif = @"NSCTFontUIFontDesignSerif";
NSString *const NSFontTextStyleBody = @"UICTFontTextStyleBody";
NSString *const NSFontTextStyleCallout = @"UICTFontTextStyleCallout";
NSString *const NSFontTextStyleCaption1 = @"UICTFontTextStyleCaption1";
NSString *const NSFontTextStyleCaption2 = @"UICTFontTextStyleCaption2";
NSString *const NSFontTextStyleFootnote = @"UICTFontTextStyleFootnote";
NSString *const NSFontTextStyleHeadline = @"UICTFontTextStyleHeadline";
NSString *const NSFontTextStyleLargeTitle = @"UICTFontTextStyleTitle0";
NSString *const NSFontTextStyleSubheadline = @"UICTFontTextStyleSubhead";
NSString *const NSFontTextStyleTitle1 = @"UICTFontTextStyleTitle1";
NSString *const NSFontTextStyleTitle2 = @"UICTFontTextStyleTitle2";
NSString *const NSFontTextStyleTitle3 = @"UICTFontTextStyleTitle3";
NSString *const NSOutlineViewDisclosureButtonKey = @"NSOutlineViewDisclosureButtonKey";
NSString *const NSPrintJobSavingFileNameExtensionHidden = @"NSPrintJobSavingFileNameExtensionHidden";
NSString *const NSScrollViewDidEndLiveMagnifyNotification = @"NSScrollViewDidEndLiveMagnifyNotification";
NSString *const NSScrollViewDidEndLiveScrollNotification = @"NSScrollViewDidEndLiveScrollNotification";
NSString *const NSScrollViewDidLiveScrollNotification = @"NSScrollViewDidLiveScrollNotification";
NSString *const NSScrollViewWillStartLiveMagnifyNotification = @"NSScrollViewWillStartLiveMagnifyNotification";
NSString *const NSScrollViewWillStartLiveScrollNotification = @"NSScrollViewWillStartLiveScrollNotification";
NSString *const NSSpeechCharacterModeProperty = @"char";
NSString *const NSSpeechModeLiteral = @"LTRL";
NSString *const NSSpeechModeNormal = @"NORM";
NSString *const NSSpeechStatusOutputPaused = @"NSSpeechStatusOutputPaused";
NSString *const NSSpeechStatusProperty = @"stat";
NSString *const NSTextListMarkerDisc = @"{disc}";
NSString *const NSViewDidUpdateTrackingAreasNotification = @"NSViewDidUpdateTrackingAreasNotification";
NSString *const NSWindowDidEndSheetNotification = @"NSWindowDidEndSheetNotification";
NSString *const NSWindowWillBeginSheetNotification = @"NSWindowWillBeginSheetNotification";
NSString *const NSImageNameGoBackTemplate = @"NSGoBackTemplate";
NSString *const NSImageNameGoForwardTemplate = @"NSGoForwardTemplate";
NSString *const NSImageNameIChatTheaterTemplate = @"NSIChatTheaterTemplate";
NSString *const NSImageNameLockLockedTemplate = @"NSLockLockedTemplate";
NSString *const NSImageNameLockUnlockedTemplate = @"NSLockUnlockedTemplate";
NSString *const NSImageNameMenuMixedStateTemplate = @"NSMenuMixedStateTemplate";
NSString *const NSImageNameQuickLookTemplate = @"NSQuickLookTemplate";
NSString *const NSImageNameShareTemplate = @"NSShareTemplate";
NSString *const NSImageNameTouchBarRotateLeftTemplate = @"NSTouchBarRotateLeftTemplate";
NSString *const NSImageNameTouchBarRotateRightTemplate = @"NSTouchBarRotateRightTemplate";
NSString *const NSImageNameTouchBarTextBoldTemplate = @"NSTouchBarTextBoldTemplate";
NSString *const NSImageNameTouchBarTextItalicTemplate = @"NSTouchBarTextItalicTemplate";
NSString *const NSImageNameTouchBarTextUnderlineTemplate = @"NSTouchBarTextUnderlineTemplate";
NSString *const NSImageNameInfo = @"NSInfo";

// binding names, the key paths Cocoa Bindings documents for them
NSString *const NSContentObjectsBinding = @"contentObjects";
NSString *const NSContentSetBinding = @"contentSet";
NSString *const NSContentArrayForMultipleSelectionBinding = @"contentArrayForMultipleSelection";
NSString *const NSSelectedObjectBinding = @"selectedObject";
NSString *const NSSelectedObjectsBinding = @"selectedObjects";
NSString *const NSTextColorBinding = @"textColor";
NSString *const NSVisibleBinding = @"visible";
NSString *const NSMaxValueBinding = @"maxValue";
NSString *const NSMinValueBinding = @"minValue";
NSString *const NSInsertsNullPlaceholderBindingOption = @"NSInsertsNullPlaceholder";

NSString *const NSImageNameAdvanced = @"NSAdvanced";
NSString *const NSImageNamePreferencesGeneral = @"NSPreferencesGeneral";
NSString *const NSImageNameFollowLinkFreestandingTemplate = @"NSFollowLinkFreestandingTemplate";
NSString *const NSImageNameAudioOutputVolumeHighTemplate = @"NSAudioOutputVolumeHighTemplate";
NSString *const NSImageNameTouchBarDeleteTemplate = @"NSTouchBarDeleteTemplate";
NSString *const NSImageNameTouchBarPauseTemplate = @"NSTouchBarPauseTemplate";
NSString *const NSImageNameTouchBarRecordStopTemplate = @"NSTouchBarRecordStopTemplate";
NSString *const NSImageNameTouchBarRefreshTemplate = @"NSTouchBarRefreshTemplate";

NSString *const NSWindowDidOrderOnScreenNotification = @"NSWindowDidOrderOnScreenNotification";
NSString *const NSWindowDidOrderOffScreenNotification = @"NSWindowDidOrderOffScreenNotification";
NSString *const NSWorkspaceMenuBarAppearanceDidChangeNotification = @"NSWorkspaceMenuBarAppearanceDidChangeNotification";
NSString *const NSRuleEditorRowsDidChangeNotification = @"NSRuleEditorRowsDidChangeNotification";
NSString *const _NSTextInputContextKeyboardTypeDidChangeNotification = @"_NSTextInputContextKeyboardTypeDidChangeNotification";
NSString *const NSTableViewRowViewKey = @"NSTableViewRowViewKey";
NSString *const NSOutlineViewShowHideButtonKey = @"NSOutlineViewShowHideButtonKey";
NSString *const NSTouchBarItemIdentifierSystemCloseButton = @"NSTouchBarItemIdentifierSystemCloseButton";

NSString *const NSAccessibilityOpenAction = @"AXOpen";
NSString *const NSAccessibilitySectionObjectKey = @"AXSectionObject";
NSString *const NSAccessibilitySectionUniqueIDKey = @"AXSectionUniqueID";
NSString *const NSAccessibilityContentIdentifier = @"AXContentIdentifier";

// the rest of the system image names, those for the Touch Bar have no picture as there is no such bar
NSString *const NSImageNameBluetoothTemplate = @"NSBluetoothTemplate";
NSString *const NSImageNameBonjour = @"NSBonjour";
NSString *const NSImageNameBookmarksTemplate = @"NSBookmarksTemplate";
NSString *const NSImageNameColorPanel = @"NSColorPanel";
NSString *const NSImageNameColumnViewTemplate = @"NSColumnViewTemplate";
NSString *const NSImageNameEnterFullScreenTemplate = @"NSEnterFullScreenTemplate";
NSString *const NSImageNameEveryone = @"NSEveryone";
NSString *const NSImageNameExitFullScreenTemplate = @"NSExitFullScreenTemplate";
NSString *const NSImageNameFlowViewTemplate = @"NSFlowViewTemplate";
NSString *const NSImageNameFolderBurnable = @"NSFolderBurnable";
NSString *const NSImageNameFolderSmart = @"NSFolderSmart";
NSString *const NSImageNameFontPanel = @"NSFontPanel";
NSString *const NSImageNameHomeTemplate = @"NSHomeTemplate";
NSString *const NSImageNameiChatTheaterTemplate = @"NSiChatTheaterTemplate";
NSString *const NSImageNameIconViewTemplate = @"NSIconViewTemplate";
NSString *const NSImageNameInvalidDataFreestandingTemplate = @"NSInvalidDataFreestandingTemplate";
NSString *const NSImageNameLeftFacingTriangleTemplate = @"NSLeftFacingTriangleTemplate";
NSString *const NSImageNameListViewTemplate = @"NSListViewTemplate";
NSString *const NSImageNameMenuOnStateTemplate = @"NSMenuOnStateTemplate";
NSString *const NSImageNameMobileMe = @"NSMobileMe";
NSString *const NSImageNamePathTemplate = @"NSPathTemplate";
NSString *const NSImageNameRefreshFreestandingTemplate = @"NSRefreshFreestandingTemplate";
NSString *const NSImageNameRevealFreestandingTemplate = @"NSRevealFreestandingTemplate";
NSString *const NSImageNameRightFacingTriangleTemplate = @"NSRightFacingTriangleTemplate";
NSString *const NSImageNameSlideshowTemplate = @"NSSlideshowTemplate";
NSString *const NSImageNameSmartBadgeTemplate = @"NSSmartBadgeTemplate";
NSString *const NSImageNameStatusNone = @"NSStatusNone";
NSString *const NSImageNameStatusPartiallyAvailable = @"NSStatusPartiallyAvailable";
NSString *const NSImageNameTouchBarAddDetailTemplate = @"NSTouchBarAddDetailTemplate";
NSString *const NSImageNameTouchBarAddTemplate = @"NSTouchBarAddTemplate";
NSString *const NSImageNameTouchBarAlarmTemplate = @"NSTouchBarAlarmTemplate";
NSString *const NSImageNameTouchBarAudioInputMuteTemplate = @"NSTouchBarAudioInputMuteTemplate";
NSString *const NSImageNameTouchBarAudioInputTemplate = @"NSTouchBarAudioInputTemplate";
NSString *const NSImageNameTouchBarAudioOutputMuteTemplate = @"NSTouchBarAudioOutputMuteTemplate";
NSString *const NSImageNameTouchBarAudioOutputVolumeHighTemplate = @"NSTouchBarAudioOutputVolumeHighTemplate";
NSString *const NSImageNameTouchBarAudioOutputVolumeLowTemplate = @"NSTouchBarAudioOutputVolumeLowTemplate";
NSString *const NSImageNameTouchBarAudioOutputVolumeMediumTemplate = @"NSTouchBarAudioOutputVolumeMediumTemplate";
NSString *const NSImageNameTouchBarAudioOutputVolumeOffTemplate = @"NSTouchBarAudioOutputVolumeOffTemplate";
NSString *const NSImageNameTouchBarColorPickerFill = @"NSTouchBarColorPickerFill";
NSString *const NSImageNameTouchBarColorPickerFont = @"NSTouchBarColorPickerFont";
NSString *const NSImageNameTouchBarColorPickerStroke = @"NSTouchBarColorPickerStroke";
NSString *const NSImageNameTouchBarCommunicationAudioTemplate = @"NSTouchBarCommunicationAudioTemplate";
NSString *const NSImageNameTouchBarCommunicationVideoTemplate = @"NSTouchBarCommunicationVideoTemplate";
NSString *const NSImageNameTouchBarComposeTemplate = @"NSTouchBarComposeTemplate";
NSString *const NSImageNameTouchBarDownloadTemplate = @"NSTouchBarDownloadTemplate";
NSString *const NSImageNameTouchBarEnterFullScreenTemplate = @"NSTouchBarEnterFullScreenTemplate";
NSString *const NSImageNameTouchBarExitFullScreenTemplate = @"NSTouchBarExitFullScreenTemplate";
NSString *const NSImageNameTouchBarFastForwardTemplate = @"NSTouchBarFastForwardTemplate";
NSString *const NSImageNameTouchBarFolderCopyToTemplate = @"NSTouchBarFolderCopyToTemplate";
NSString *const NSImageNameTouchBarFolderMoveToTemplate = @"NSTouchBarFolderMoveToTemplate";
NSString *const NSImageNameTouchBarFolderTemplate = @"NSTouchBarFolderTemplate";
NSString *const NSImageNameTouchBarGetInfoTemplate = @"NSTouchBarGetInfoTemplate";
NSString *const NSImageNameTouchBarHistoryTemplate = @"NSTouchBarHistoryTemplate";
NSString *const NSImageNameTouchBarIconViewTemplate = @"NSTouchBarIconViewTemplate";
NSString *const NSImageNameTouchBarListViewTemplate = @"NSTouchBarListViewTemplate";
NSString *const NSImageNameTouchBarMailTemplate = @"NSTouchBarMailTemplate";
NSString *const NSImageNameTouchBarNewFolderTemplate = @"NSTouchBarNewFolderTemplate";
NSString *const NSImageNameTouchBarNewMessageTemplate = @"NSTouchBarNewMessageTemplate";
NSString *const NSImageNameTouchBarOpenInBrowserTemplate = @"NSTouchBarOpenInBrowserTemplate";
NSString *const NSImageNameTouchBarPlayPauseTemplate = @"NSTouchBarPlayPauseTemplate";
NSString *const NSImageNameTouchBarPlayTemplate = @"NSTouchBarPlayTemplate";
NSString *const NSImageNameTouchBarPlayheadTemplate = @"NSTouchBarPlayheadTemplate";
NSString *const NSImageNameTouchBarQuickLookTemplate = @"NSTouchBarQuickLookTemplate";
NSString *const NSImageNameTouchBarRecordStartTemplate = @"NSTouchBarRecordStartTemplate";
NSString *const NSImageNameTouchBarRemoveTemplate = @"NSTouchBarRemoveTemplate";
NSString *const NSImageNameTouchBarRewindTemplate = @"NSTouchBarRewindTemplate";
NSString *const NSImageNameTouchBarShareTemplate = @"NSTouchBarShareTemplate";
NSString *const NSImageNameTouchBarSidebarTemplate = @"NSTouchBarSidebarTemplate";
NSString *const NSImageNameTouchBarSkipAhead15SecondsTemplate = @"NSTouchBarSkipAhead15SecondsTemplate";
NSString *const NSImageNameTouchBarSkipAhead30SecondsTemplate = @"NSTouchBarSkipAhead30SecondsTemplate";
NSString *const NSImageNameTouchBarSkipAheadTemplate = @"NSTouchBarSkipAheadTemplate";
NSString *const NSImageNameTouchBarSkipBack15SecondsTemplate = @"NSTouchBarSkipBack15SecondsTemplate";
NSString *const NSImageNameTouchBarSkipBack30SecondsTemplate = @"NSTouchBarSkipBack30SecondsTemplate";
NSString *const NSImageNameTouchBarSkipBackTemplate = @"NSTouchBarSkipBackTemplate";
NSString *const NSImageNameTouchBarSkipToEndTemplate = @"NSTouchBarSkipToEndTemplate";
NSString *const NSImageNameTouchBarSkipToStartTemplate = @"NSTouchBarSkipToStartTemplate";
NSString *const NSImageNameTouchBarSlideshowTemplate = @"NSTouchBarSlideshowTemplate";
NSString *const NSImageNameTouchBarTagIconTemplate = @"NSTouchBarTagIconTemplate";
NSString *const NSImageNameTouchBarTextBoxTemplate = @"NSTouchBarTextBoxTemplate";
NSString *const NSImageNameTouchBarTextCenterAlignTemplate = @"NSTouchBarTextCenterAlignTemplate";
NSString *const NSImageNameTouchBarTextJustifiedAlignTemplate = @"NSTouchBarTextJustifiedAlignTemplate";
NSString *const NSImageNameTouchBarTextLeftAlignTemplate = @"NSTouchBarTextLeftAlignTemplate";
NSString *const NSImageNameTouchBarTextListTemplate = @"NSTouchBarTextListTemplate";
NSString *const NSImageNameTouchBarTextRightAlignTemplate = @"NSTouchBarTextRightAlignTemplate";
NSString *const NSImageNameTouchBarTextStrikethroughTemplate = @"NSTouchBarTextStrikethroughTemplate";
NSString *const NSImageNameTouchBarUserAddTemplate = @"NSTouchBarUserAddTemplate";
NSString *const NSImageNameTouchBarUserGroupTemplate = @"NSTouchBarUserGroupTemplate";
NSString *const NSImageNameTouchBarUserTemplate = @"NSTouchBarUserTemplate";
NSString *const NSImageNameTouchBarVolumeDownTemplate = @"NSTouchBarVolumeDownTemplate";
NSString *const NSImageNameTouchBarVolumeUpTemplate = @"NSTouchBarVolumeUpTemplate";
NSString *const NSImageNameUserAccounts = @"NSUserAccounts";
NSString *const NSImageNameUserGroup = @"NSUserGroup";
NSString *const NSImageNameUserGuest = @"NSUserGuest";

// what a text field is for, nothing here fills fields in yet
NSString *const NSTextContentTypeURL = @"NSTextContentTypeURL";
NSString *const NSTextContentTypeAddressCity = @"NSTextContentTypeAddressCity";
NSString *const NSTextContentTypeAddressCityAndState = @"NSTextContentTypeAddressCityAndState";
NSString *const NSTextContentTypeAddressState = @"NSTextContentTypeAddressState";
NSString *const NSTextContentTypeBirthdate = @"NSTextContentTypeBirthdate";
NSString *const NSTextContentTypeBirthdateDay = @"NSTextContentTypeBirthdateDay";
NSString *const NSTextContentTypeBirthdateMonth = @"NSTextContentTypeBirthdateMonth";
NSString *const NSTextContentTypeBirthdateYear = @"NSTextContentTypeBirthdateYear";
NSString *const NSTextContentTypeCountryName = @"NSTextContentTypeCountryName";
NSString *const NSTextContentTypeCreditCardExpiration = @"NSTextContentTypeCreditCardExpiration";
NSString *const NSTextContentTypeCreditCardExpirationMonth = @"NSTextContentTypeCreditCardExpirationMonth";
NSString *const NSTextContentTypeCreditCardExpirationYear = @"NSTextContentTypeCreditCardExpirationYear";
NSString *const NSTextContentTypeCreditCardFamilyName = @"NSTextContentTypeCreditCardFamilyName";
NSString *const NSTextContentTypeCreditCardGivenName = @"NSTextContentTypeCreditCardGivenName";
NSString *const NSTextContentTypeCreditCardMiddleName = @"NSTextContentTypeCreditCardMiddleName";
NSString *const NSTextContentTypeCreditCardName = @"NSTextContentTypeCreditCardName";
NSString *const NSTextContentTypeCreditCardNumber = @"NSTextContentTypeCreditCardNumber";
NSString *const NSTextContentTypeCreditCardSecurityCode = @"NSTextContentTypeCreditCardSecurityCode";
NSString *const NSTextContentTypeCreditCardType = @"NSTextContentTypeCreditCardType";
NSString *const NSTextContentTypeDateTime = @"NSTextContentTypeDateTime";
NSString *const NSTextContentTypeEmailAddress = @"NSTextContentTypeEmailAddress";
NSString *const NSTextContentTypeFamilyName = @"NSTextContentTypeFamilyName";
NSString *const NSTextContentTypeFlightNumber = @"NSTextContentTypeFlightNumber";
NSString *const NSTextContentTypeFullStreetAddress = @"NSTextContentTypeFullStreetAddress";
NSString *const NSTextContentTypeGivenName = @"NSTextContentTypeGivenName";
NSString *const NSTextContentTypeJobTitle = @"NSTextContentTypeJobTitle";
NSString *const NSTextContentTypeLocation = @"NSTextContentTypeLocation";
NSString *const NSTextContentTypeMiddleName = @"NSTextContentTypeMiddleName";
NSString *const NSTextContentTypeName = @"NSTextContentTypeName";
NSString *const NSTextContentTypeNamePrefix = @"NSTextContentTypeNamePrefix";
NSString *const NSTextContentTypeNameSuffix = @"NSTextContentTypeNameSuffix";
NSString *const NSTextContentTypeNewPassword = @"NSTextContentTypeNewPassword";
NSString *const NSTextContentTypeNickname = @"NSTextContentTypeNickname";
NSString *const NSTextContentTypeOneTimeCode = @"NSTextContentTypeOneTimeCode";
NSString *const NSTextContentTypeOrganizationName = @"NSTextContentTypeOrganizationName";
NSString *const NSTextContentTypePassword = @"NSTextContentTypePassword";
NSString *const NSTextContentTypePostalCode = @"NSTextContentTypePostalCode";
NSString *const NSTextContentTypeShipmentTrackingNumber = @"NSTextContentTypeShipmentTrackingNumber";
NSString *const NSTextContentTypeStreetAddressLine1 = @"NSTextContentTypeStreetAddressLine1";
NSString *const NSTextContentTypeStreetAddressLine2 = @"NSTextContentTypeStreetAddressLine2";
NSString *const NSTextContentTypeSublocality = @"NSTextContentTypeSublocality";
NSString *const NSTextContentTypeTelephoneNumber = @"NSTextContentTypeTelephoneNumber";
NSString *const NSTextContentTypeUsername = @"NSTextContentTypeUsername";

// the four character selectors the Speech Synthesis Manager documents
NSString *const NSSpeechPitchBaseProperty = @"pbas";
NSString *const NSSpeechPitchModProperty = @"pmod";
NSString *const NSSpeechInputModeProperty = @"inpt";
NSString *const NSSpeechNumberModeProperty = @"nmbr";
NSString *const NSSpeechRateProperty = @"rate";
NSString *const NSSpeechVolumeProperty = @"volm";
NSString *const NSSpeechResetProperty = @"rset";
NSString *const NSSpeechCurrentVoiceProperty = @"cvox";
NSString *const NSSpeechCommandDelimiterProperty = @"dlim";
NSString *const NSSpeechOutputToFileURLProperty = @"opaf";
NSString *const NSSpeechRecentSyncProperty = @"sync";
NSString *const NSSpeechPhonemeSymbolsProperty = @"phsy";
NSString *const NSSpeechErrorsProperty = @"erro";
NSString *const NSSpeechSynthesizerInfoProperty = @"vers";
NSString *const NSSpeechModeText = @"TEXT";
NSString *const NSSpeechModePhoneme = @"PHON";
NSString *const NSSpeechStatusOutputBusy = @"NSSpeechStatusOutputBusy";
NSString *const NSSpeechStatusNumberOfCharactersLeft = @"NSSpeechStatusNumberOfCharactersLeft";
NSString *const NSSpeechStatusPhonemeCode = @"NSSpeechStatusPhonemeCode";

NSString *const NSContentObjectBinding = @"contentObject";
NSString *const NSTextEncodingNameDocumentOption = @"TextEncodingName";
NSString *const NSPasteboardNameFont = @"NSFontPboard";
NSString *const NSPasteboardNameRuler = @"NSRulerPboard";
NSString *const NSWorkspaceDidHideApplicationNotification = @"NSWorkspaceDidHideApplicationNotification";
NSString *const NSWorkspaceDidUnhideApplicationNotification = @"NSWorkspaceDidUnhideApplicationNotification";
NSString *const NSApplicationDidChangeOcclusionStateNotification = @"NSApplicationDidChangeOcclusionStateNotification";

@implementation NSApplication (NSUserInterfaceItemSearching)

static NSMutableArray *searchHandlers;

- (void)registerUserInterfaceItemSearchHandler:(id<NSUserInterfaceItemSearching>)handler {
    if (searchHandlers == nil)
        searchHandlers = [NSMutableArray new];
    if (handler != nil && [searchHandlers indexOfObjectIdenticalTo:handler] == NSNotFound)
        [searchHandlers addObject:handler];
}

- (void)unregisterUserInterfaceItemSearchHandler:(id<NSUserInterfaceItemSearching>)handler {
    [searchHandlers removeObjectIdenticalTo:handler];
}

- (BOOL)searchString:(NSString *)searchString inUserInterfaceItemString:(NSString *)stringToSearch
         searchRange:(NSRange)searchRange foundRange:(NSRange *)foundRange {
    NSRange found = NSMakeRange(NSNotFound, 0);

    if ([searchString length] > 0 && stringToSearch != nil)
        found = [stringToSearch rangeOfString:searchString options:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch range:searchRange];
    if (foundRange != NULL)
        *foundRange = found;
    return found.location != NSNotFound;
}

@end

// NSUserInterfaceItemIdentification, which views and windows have themselves
#define IDENTIFIER(cls) \
@implementation cls (PDIdentifier) \
- (NSString *)identifier { return objc_getAssociatedObject(self, @selector(identifier)); } \
- (void)setIdentifier:(NSString *)identifier \
{ \
    objc_setAssociatedObject(self, @selector(identifier), identifier, OBJC_ASSOCIATION_COPY); \
} \
@end

IDENTIFIER(NSViewController)
IDENTIFIER(NSCell)
IDENTIFIER(NSMenu)

// The compiler leaves out a protocol that no class here adopts, and an app that looks one up by its name finds nothing.
// WezTerm stops when NSTextInputClient is missing
__attribute__((used)) static void keepProtocols(void)
{
    Protocol *const protocols[] = {
        @protocol(NSAccessibilityElement), @protocol(NSAnimatablePropertyContainer),
        @protocol(NSAppearanceCustomization), @protocol(NSApplicationDelegate), @protocol(NSChangeSpelling),
        @protocol(NSColorPickingCustom), @protocol(NSColorPickingDefault), @protocol(NSControlTextEditingDelegate),
        @protocol(NSDraggingInfo), @protocol(NSDraggingSource), @protocol(NSFilePromiseProviderDelegate),
        @protocol(NSGestureRecognizerDelegate), @protocol(NSGlyphStorage), @protocol(NSHapticFeedbackPerformer),
        @protocol(NSIgnoreMisspelledWords), @protocol(NSLayoutManagerDelegate), @protocol(NSMenuDelegate),
        @protocol(NSOpenSavePanelDelegate), @protocol(NSPasteboardItemDataProvider), @protocol(NSPasteboardReading),
        @protocol(NSPasteboardWriting), @protocol(NSPathControlDelegate), @protocol(NSPopoverDelegate),
        @protocol(NSServicesMenuRequestor), @protocol(NSSpeechSynthesizerDelegate), @protocol(NSTableViewDataSource),
        @protocol(NSTableViewDelegate), @protocol(NSTextAttachmentCell), @protocol(NSTextFieldDelegate),
        @protocol(NSTextInput), @protocol(NSTextInputClient), @protocol(NSTouchBarDelegate),
        @protocol(NSUserActivityRestoring), @protocol(NSUserInterfaceItemSearching),
        @protocol(NSUserNotificationCenterDelegate), @protocol(NSValidatedUserInterfaceItem),
        @protocol(NSViewContentSelectionInfo), @protocol(NSWindowDelegate),
    };

    (void)protocols;
}
