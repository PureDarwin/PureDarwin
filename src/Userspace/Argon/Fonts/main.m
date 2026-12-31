// main.m - Fonts: font management utility
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import "PDUtility.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef NS_ENUM(NSInteger, FontsSource) {
    FontsSourceAll,
    FontsSourceComputer,
    FontsSourceUser,
};

static const CGFloat sourceWidth = 132;
static const CGFloat sourceHeadingHeight = 32;
static const CGFloat familyWidth = 228;
static const CGFloat toolbarControlsWidth = 360;
static const CGFloat previewControlsHeight = 42;
static const CGFloat defaultPreviewSize = 28;

static NSString *userFontsDirectory(void)
{
    return [[NSHomeDirectory() stringByResolvingSymlinksInPath]
        stringByAppendingPathComponent:@"Library/Fonts"];
}

static BOOL isUserFontPath(NSString *path)
{
    NSString *prefix = [userFontsDirectory() stringByAppendingString:@"/"];
    return [[path stringByResolvingSymlinksInPath] hasPrefix:prefix];
}

static BOOL isRegularFile(NSString *path)
{
    NSDictionary *attributes = [[NSFileManager defaultManager] attributesOfItemAtPath:path error:NULL];
    return [[attributes objectForKey:NSFileType] isEqualToString:NSFileTypeRegular];
}

static NSSet *embeddedFontFamilies(NSString *path)
{
    NSMutableSet *families = [NSMutableSet set];
    if (!isRegularFile(path))
        return families;

    NSURL *url = [NSURL fileURLWithPath:path];
    CFArrayRef descriptors = CTFontManagerCreateFontDescriptorsFromURL((CFURLRef)url);
    if (!descriptors)
        return families;

    for (CFIndex i = 0; i < CFArrayGetCount(descriptors); i++) {
        CTFontDescriptorRef descriptor = CFArrayGetValueAtIndex(descriptors, i);
        CFDictionaryRef attributes = CTFontDescriptorCopyAttributes(descriptor);
        NSString *family = (NSString *)CFDictionaryGetValue(attributes, kCTFontFamilyNameAttribute);
        if (family)
            [families addObject:[family lowercaseString]];
        CFRelease(attributes);
    }
    CFRelease(descriptors);
    return families;
}

@interface FontsListCell : NSTextFieldCell {
    NSImage *_icon;
}
@property (retain) NSImage *icon;
@end

@implementation FontsListCell

@synthesize icon = _icon;

- (NSRect)titleRectForBounds:(NSRect)bounds
{
    NSRect title = [super titleRectForBounds:NSInsetRect(bounds, 14, 0)];
    CGFloat iconSpace = _icon ? 22 : 0;
    NSFont *font = [self font];
    CGFloat height = MIN(NSHeight(title), ceil([font ascender] - [font descender]));

    title.origin.x += iconSpace;
    title.size.width = MAX(0, NSWidth(title) - iconSpace);
    title.origin.y = floor(NSMidY(title) - height / 2);
    title.size.height = height;
    return title;
}

- (void)drawInteriorWithFrame:(NSRect)frame inView:(NSView *)view
{
    if (_icon) {
        NSRect iconFrame = NSMakeRect(NSMinX(frame) + 16, floor(NSMidY(frame) - 8), 16, 16);
        [_icon drawInRect:iconFrame fromRect:NSZeroRect operation:NSCompositeSourceOver
                 fraction:1 respectFlipped:YES hints:@{}];
    }
    [super drawInteriorWithFrame:frame inView:view];
}

- (void)dealloc
{
    [_icon release];
    [super dealloc];
}

@end

@interface FontsListView : NSTableView
@end

@implementation FontsListView

- (void)highlightSelectionInClipRect:(NSRect)clip
{
    NSInteger row = [self selectedRow];
    if (row < 0)
        return;

    NSRect selection = NSInsetRect([self rectOfRow:row], 8, 2);
    if (!NSIntersectsRect(selection, clip))
        return;

    BOOL familyList = [self selectionHighlightStyle] != NSTableViewSelectionHighlightStyleSourceList;
    BOOL active = [[self window] isKeyWindow] && [[self window] firstResponder] == self;
    NSColor *color = familyList && active ? PDAlpha([NSColor controlAccentColor], .24) :
        PDAlpha(PDColor(0x000000, 0xffffff), .10);
    PDFillRounded(selection, 6, color);
}

@end

@interface FontsSidebarView : NSView
@end

@implementation FontsSidebarView

- (BOOL)isFlipped
{
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    NSRect sidebar = [self bounds];
    sidebar.size.width -= 1;
    PDDrawSidebar(sidebar);
    PDDrawSectionHeading(NSLocalizedString(@"Library", @"Font sources"), NSMakePoint(16, 12));
}

@end

@interface FontsPreviewPane : NSView
@end

@implementation FontsPreviewPane

- (void)drawRect:(NSRect)dirty
{
    [[NSColor textBackgroundColor] setFill];
    NSRectFill(dirty);
}

@end

// Keep AppKit's button behavior and use the same drawing as Disks.
@interface FontsToolbarButtonCell : NSButtonCell {
    PDToolButton *_tool;
}
- (instancetype)initWithGlyph:(NSString *)glyph title:(NSString *)title;
@end

@implementation FontsToolbarButtonCell

- (instancetype)initWithGlyph:(NSString *)glyph title:(NSString *)title
{
    self = [super initTextCell:title];
    if (self)
        _tool = [[PDToolButton buttonWithGlyph:glyph label:title target:nil action:NULL] retain];
    return self;
}

- (NSSize)cellSize
{
    return NSMakeSize([_tool width], 26);
}

- (void)drawWithFrame:(NSRect)frame inView:(NSView *)view
{
    _tool->enabled = [self isEnabled];
    _tool->on = [self isHighlighted];
    [_tool drawAt:frame.origin height:NSHeight(frame) onDark:NO];
}

- (void)dealloc
{
    [_tool release];
    [super dealloc];
}

@end

@interface FontsHeaderView : NSView
@end

@implementation FontsHeaderView

- (BOOL)isFlipped
{
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    NSRect bounds = [self bounds];
    NSRect bar = bounds;
    CGFloat titleX = PDLightsWidth(self);

    bar.size.height -= 1;
    PDDrawToolbar(self, bar);
    PDDrawTitle(NSLocalizedString(@"Fonts", @""), nil,
                NSMakePoint(titleX, NSMidY(bounds)),
                NSWidth(bounds) - titleX - toolbarControlsWidth, NO);
}

@end

@interface FontsController : NSObject <NSTableViewDataSource, NSTableViewDelegate, NSTextFieldDelegate> {
    NSWindow *_window;
    NSTableView *_sourceTable;
    NSTableView *_familyTable;
    NSSearchField *_search;
    NSComboBox *_sizePicker;
    CGFloat _previewSize;
    NSButton *_removeButton;
    NSView *_previewPane;
    NSTextField *_emptyLabel;
    NSArray *_sources;
    NSArray *_familyNames;
    NSArray *_facesBySource;
    NSDictionary *_userFiles;
    NSArray *_visibleFamilies;
    BOOL _reloadingFamilies;
    NSTextView *_preview;
}
@end

@implementation FontsController

- (void)buildMenu
{
    NSMenu *windowMenu;
    NSMenu *main = PDStandardMenus(NSLocalizedString(@"Fonts", @""), &windowMenu);
    NSMenu *view = PDAddMenu(main, NSLocalizedString(@"View", @""));
    [PDAddItem(view, NSLocalizedString(@"Search", @""), @selector(find:), @"f", 0) setTarget:self];
    [PDAddItem(main, NSLocalizedString(@"Window", @""), NULL, @"", 0) setSubmenu:windowMenu];
    [NSApp setMainMenu:main];
}

- (NSButton *)newToolbarButton:(NSString *)title glyph:(NSString *)glyph action:(SEL)action right:(CGFloat)right
{
    FontsToolbarButtonCell *cell = [[FontsToolbarButtonCell alloc] initWithGlyph:glyph title:title];
    NSSize size = [cell cellSize];
    NSButton *button = [[NSButton alloc] initWithFrame:
        NSMakeRect(right - size.width, floor((PD_TOOLBAR_H - size.height) / 2), size.width, size.height)];

    [button setCell:cell];
    [cell release];
    [button setButtonType:NSMomentaryPushInButton];
    [button setTarget:self];
    [button setAction:action];
    [button setAutoresizingMask:NSViewMinXMargin];
    return button;
}

- (void)buildToolbarInView:(NSView *)header
{
    CGFloat searchX = NSWidth([header bounds]) - toolbarControlsWidth + 170;
    _removeButton = [self newToolbarButton:NSLocalizedString(@"Remove…", @"Remove the selected user fonts")
                                     glyph:@"minus" action:@selector(removeFonts:) right:searchX - 10];
    [_removeButton setEnabled:NO];

    NSButton *add = [self newToolbarButton:NSLocalizedString(@"Add…", @"Install a font file")
                                     glyph:@"plus" action:@selector(addFont:) right:NSMinX([_removeButton frame]) - 2];
    [header addSubview:add];
    [add release];
    [header addSubview:_removeButton];

    _search = [[NSSearchField alloc] initWithFrame:NSMakeRect(searchX, 10, 180, 24)];
    [_search setFont:PDFont(@"Inter-Regular", 12)];
    [_search setDrawsBackground:YES];
    [_search setBackgroundColor:PDColor(0xfafafa, 0x38383a)];
    [_search setPlaceholderString:NSLocalizedString(@"Search families", @"Font family search")];
    [_search setEditable:YES];
    [_search setScrollable:YES];
    [_search setDelegate:self];
    [_search setTarget:self];
    [_search setAction:@selector(searchChanged:)];
    [_search setAutoresizingMask:NSViewMinXMargin];
    [header addSubview:_search];
}

- (void)find:(id)sender
{
    [_search selectText:sender];
}

- (NSTableView *)newListInView:(NSView *)content frame:(NSRect)frame
              backgroundColor:(NSColor *)color scrollable:(BOOL)scrollable
{
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:frame];
    [scroll setBackgroundColor:color];
    [scroll setHasVerticalScroller:scrollable];
    [scroll setAutoresizingMask:NSViewHeightSizable];

    NSSize size = [scroll contentSize];
    NSTableView *table = [[FontsListView alloc] initWithFrame:NSMakeRect(0, 0, size.width, size.height)];
    NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:@"name"];
    FontsListCell *cell = [[FontsListCell alloc] initTextCell:@""];
    [cell setFont:PDFont(@"Inter-Regular", 13)];
    [cell setEditable:NO];
    [cell setLineBreakMode:NSLineBreakByTruncatingTail];
    [column setDataCell:cell];
    [column setWidth:size.width];
    [column setEditable:NO];
    [table addTableColumn:column];
    [table setHeaderView:nil];
    [table setBackgroundColor:color];
    [table setRowHeight:24];
    [table setColumnAutoresizingStyle:NSTableViewLastColumnOnlyAutoresizingStyle];
    [scroll setDocumentView:table];
    [content addSubview:scroll];
    [cell release];
    [column release];
    [scroll release];
    return table;
}

- (void)buildBrowser
{
    NSView *content = [_window contentView];
    NSRect frame = [content bounds];
    frame.size.height -= PD_TOOLBAR_H;
    frame.size.width = sourceWidth;

    NSView *sidebar = [[FontsSidebarView alloc] initWithFrame:frame];
    [sidebar setAutoresizingMask:NSViewHeightSizable];
    [content addSubview:sidebar];

    NSRect sourceList = [sidebar bounds];
    sourceList.origin.y += sourceHeadingHeight;
    sourceList.size.height -= sourceHeadingHeight;
    sourceList.size.width -= 1;
    _sourceTable = [self newListInView:sidebar frame:sourceList
                      backgroundColor:PDColor(0xe8e6e6, 0x302e30) scrollable:NO];
    [_sourceTable setSelectionHighlightStyle:NSTableViewSelectionHighlightStyleSourceList];
    [_sourceTable setAllowsEmptySelection:NO];
    [_sourceTable setDataSource:self];
    [_sourceTable setDelegate:self];
    [sidebar release];

    frame.origin.x = NSMaxX(frame);
    frame.size.width = familyWidth;
    _familyTable = [self newListInView:content frame:frame
                      backgroundColor:PDColor(0xf4f3f3, 0x262426) scrollable:YES];
    [_familyTable setDataSource:self];
    [_familyTable setDelegate:self];

    CGFloat previewX = NSMaxX(frame);
    NSRect previewFrame = NSMakeRect(previewX, NSMinY(frame),
                                     NSMaxX([content bounds]) - previewX, NSHeight(frame));
    [self buildPreviewInView:content frame:previewFrame];

    NSRect emptyFrame = NSMakeRect(NSMinX(frame) + 16, floor(NSMidY(frame) - 12),
                                    NSMaxX(previewFrame) - NSMinX(frame) - 32, 24);
    _emptyLabel = [[NSTextField alloc] initWithFrame:emptyFrame];
    [_emptyLabel setEditable:NO];
    [_emptyLabel setSelectable:NO];
    [_emptyLabel setBezeled:NO];
    [_emptyLabel setDrawsBackground:NO];
    [_emptyLabel setAlignment:NSCenterTextAlignment];
    [_emptyLabel setFont:PDFont(@"Inter-Regular", 13)];
    [_emptyLabel setTextColor:[NSColor secondaryLabelColor]];
    [_emptyLabel setAutoresizingMask:NSViewWidthSizable | NSViewMinYMargin | NSViewMaxYMargin];
    [content addSubview:_emptyLabel];
}

- (void)buildPreviewInView:(NSView *)content frame:(NSRect)frame
{
    NSView *pane = [[FontsPreviewPane alloc] initWithFrame:frame];
    _previewPane = pane;
    [pane setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [content addSubview:pane];

    NSRect specimen = [pane bounds];
    specimen.size.height -= previewControlsHeight;
    NSScrollView *previewScroll = [[NSScrollView alloc] initWithFrame:specimen];
    [previewScroll setBackgroundColor:[NSColor textBackgroundColor]];
    [previewScroll setHasVerticalScroller:YES];
    [previewScroll setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];

    NSSize textSize = [previewScroll contentSize];
    _preview = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, textSize.width, textSize.height)];
    [_preview setEditable:YES];
    [_preview setRichText:NO];
    [_preview setAllowsUndo:YES];
    [_preview setVerticallyResizable:YES];
    [_preview setHorizontallyResizable:NO];
    [_preview setMaxSize:NSMakeSize(1e7, 1e7)];
    [_preview setAutoresizingMask:NSViewWidthSizable];
    [[_preview textContainer] setWidthTracksTextView:YES];
    [_preview setBackgroundColor:[NSColor textBackgroundColor]];
    [_preview setTextContainerInset:NSMakeSize(18, 8)];
    [_preview setString:NSLocalizedString(
        @"ABCDEFGHIJKLMNOPQRSTUVWXYZ\n"
        @"abcdefghijklmnopqrstuvwxyz\n"
        @"0123456789",
        @"Editable font preview specimen")];
    [_preview setFont:[NSFont systemFontOfSize:_previewSize]];

    [previewScroll setDocumentView:_preview];
    [pane addSubview:previewScroll];
    [previewScroll release];

    _sizePicker = [[NSComboBox alloc] initWithFrame:NSMakeRect(
        NSMaxX([pane bounds]) - 92, NSMaxY([pane bounds]) - 34, 76, 24)];
    [_sizePicker addItemsWithObjectValues:@[@"12", @"18", @"24", @"28", @"36", @"48", @"72", @"96"]];
    [_sizePicker setStringValue:[NSString stringWithFormat:@"%g", _previewSize]];
    [_sizePicker setToolTip:NSLocalizedString(@"Preview size in points", @"")];
    [[_sizePicker cell] setSendsActionOnEndEditing:YES];
    [_sizePicker setTarget:self];
    [_sizePicker setAction:@selector(changePreviewSize:)];
    [_sizePicker setAutoresizingMask:NSViewMinXMargin | NSViewMinYMargin];
    [pane addSubview:_sizePicker];
    [pane release];
}

- (FontsSource)currentSource
{
    NSInteger row = [_sourceTable selectedRow];
    return row < 0 ? FontsSourceAll : (FontsSource)row;
}

- (NSString *)selectedFamily
{
    NSInteger row = [_familyTable selectedRow];
    if (row < 0 || (NSUInteger)row >= [_visibleFamilies count])
        return nil;
    return [_visibleFamilies objectAtIndex:row];
}

- (void)updatePreview
{
    NSString *family = [self selectedFamily];
    NSDictionary *faces = [_facesBySource objectAtIndex:[self currentSource]];
    NSString *face = family ? [faces objectForKey:family] : nil;
    NSFont *font = face ? [NSFont fontWithName:face size:_previewSize] : nil;
    [_preview setFont:font ?: [NSFont systemFontOfSize:_previewSize]];
    [_removeButton setEnabled:family && [self currentSource] != FontsSourceComputer &&
        [[_userFiles objectForKey:family] count] > 0];
}

- (void)filterFamiliesSelecting:(NSString *)selected
{
    NSString *search = [[_search stringValue]
        stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    NSDictionary *faces = [_facesBySource objectAtIndex:[self currentSource]];
    NSMutableArray *visible = [[NSMutableArray alloc] init];

    for (NSString *family in _familyNames) {
        if ([faces objectForKey:family] &&
            (![search length] || [family rangeOfString:search options:NSCaseInsensitiveSearch].location != NSNotFound))
            [visible addObject:family];
    }

    _reloadingFamilies = YES;
    [_familyTable deselectAll:self];
    [_visibleFamilies release];
    _visibleFamilies = visible;
    [_familyTable reloadData];

    BOOL empty = [visible count] == 0;
    [[_familyTable enclosingScrollView] setHidden:empty];
    [_previewPane setHidden:empty];
    [_emptyLabel setHidden:!empty];
    if (empty) {
        NSString *message = NSLocalizedString(@"No fonts in this library.", @"Empty library");
        if ([faces count])
            message = NSLocalizedString(@"No matching fonts.", @"Empty search results");
        else if ([self currentSource] == FontsSourceUser)
            message = NSLocalizedString(@"No user fonts. Choose Add to install one.", @"Empty user library");
        [_emptyLabel setStringValue:message];
    } else {
        NSUInteger row = selected ? [visible indexOfObject:selected] : NSNotFound;
        if (row == NSNotFound)
            row = 0;
        [_familyTable selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
        [_familyTable scrollRowToVisible:row];
    }
    _reloadingFamilies = NO;
    [self updatePreview];
}

- (void)reloadCatalogSelecting:(NSString *)selected
{
    NSMutableDictionary *all = [NSMutableDictionary dictionary];
    NSMutableDictionary *computer = [NSMutableDictionary dictionary];
    NSMutableDictionary *user = [NSMutableDictionary dictionary];
    NSMutableDictionary *userFiles = [[NSMutableDictionary alloc] init];
    NSMutableDictionary *embeddedFamiliesByPath = [NSMutableDictionary dictionary];

    // CoreText returns matches in order of preference for an upright, regular face.
    CTFontDescriptorRef query = CTFontDescriptorCreateWithAttributes(NULL);
    CFArrayRef matches = CTFontDescriptorCreateMatchingFontDescriptors(query, NULL);
    CFRelease(query);

    for (CFIndex i = 0; matches && i < CFArrayGetCount(matches); i++) {
        CTFontDescriptorRef descriptor = CFArrayGetValueAtIndex(matches, i);
        CFDictionaryRef attributes = CTFontDescriptorCopyAttributes(descriptor);
        NSString *family = (NSString *)CFDictionaryGetValue(attributes, kCTFontFamilyNameAttribute);
        NSString *face = (NSString *)CFDictionaryGetValue(attributes, kCTFontNameAttribute);
        NSURL *url = (NSURL *)CFDictionaryGetValue(attributes, kCTFontURLAttribute);
        NSString *path = [url path];
        BOOL personal = isUserFontPath(path);
        NSMutableDictionary *faces = personal ? user : computer;

        if (family && face) {
            if (![all objectForKey:family])
                [all setObject:face forKey:family];
            if (![faces objectForKey:family])
                [faces setObject:face forKey:family];
            if (personal) {
                NSSet *embeddedFamilies = [embeddedFamiliesByPath objectForKey:path];
                if (!embeddedFamilies) {
                    embeddedFamilies = embeddedFontFamilies(path);
                    [embeddedFamiliesByPath setObject:embeddedFamilies forKey:path];
                }
                // Registry stand-ins may point at the same file with a different family name.
                if ([embeddedFamilies containsObject:[family lowercaseString]]) {
                    NSMutableSet *files = [userFiles objectForKey:family];
                    if (!files) {
                        files = [NSMutableSet set];
                        [userFiles setObject:files forKey:family];
                    }
                    [files addObject:path];
                }
            }
        }
        CFRelease(attributes);
    }
    if (matches)
        CFRelease(matches);

    [_facesBySource release];
    _facesBySource = [[NSArray alloc] initWithObjects:all, computer, user, nil];
    [_familyNames release];
    _familyNames = [[[all allKeys] sortedArrayUsingSelector:@selector(localizedCaseInsensitiveCompare:)] retain];
    [_userFiles release];
    _userFiles = userFiles;
    [self filterFamiliesSelecting:selected];
}

- (void)showError:(NSString *)title detail:(NSString *)detail
{
    NSAlert *alert = [[NSAlert alloc] init];
    [alert setMessageText:title];
    [alert setInformativeText:detail];
    [alert runModal];
    [alert release];
}

- (void)addFont:(id)sender
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    [panel setAllowedFileTypes:@[@"otf", @"ttf", @"otc", @"ttc", @"dfont"]];
    [panel setAllowsMultipleSelection:NO];
    [panel setCanChooseDirectories:NO];
    if ([panel runModal] != NSOKButton || ![[panel filenames] count])
        return;

    NSString *source = [[[panel filenames] objectAtIndex:0] stringByResolvingSymlinksInPath];
    NSURL *sourceURL = [NSURL fileURLWithPath:source];
    NSString *title = NSLocalizedString(@"Could not install font", @"Font installation error");
    CFArrayRef descriptors = isRegularFile(source) ?
        CTFontManagerCreateFontDescriptorsFromURL((CFURLRef)sourceURL) : NULL;
    if (!descriptors) {
        [self showError:title detail:NSLocalizedString(@"Choose a readable font file.", @"")];
        return;
    }
    NSString *family = (NSString *)CTFontDescriptorCopyAttribute(
        CFArrayGetValueAtIndex(descriptors, 0), kCTFontFamilyNameAttribute);
    [family autorelease];
    CFRelease(descriptors);

    NSFileManager *manager = [NSFileManager defaultManager];
    NSString *directory = userFontsDirectory();
    NSError *error = nil;
    if (![directory isEqualToString:[directory stringByResolvingSymlinksInPath]]) {
        [self showError:title detail:NSLocalizedString(@"The user Fonts folder points outside its usual location.", @"")];
        return;
    }
    if (![manager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:&error]) {
        [self showError:title detail:[error localizedDescription]];
        return;
    }

    // Stage the copy on the same filesystem so publishing it cannot overwrite an existing font.
    NSString *pattern = [directory stringByAppendingPathComponent:@".install.XXXXXX"];
    char *scratch = strdup([pattern fileSystemRepresentation]);
    if (scratch == NULL || mkdtemp(scratch) == NULL) {
        int failure = errno;
        free(scratch);
        [self showError:title detail:[[NSError errorWithDomain:NSPOSIXErrorDomain code:failure userInfo:nil] localizedDescription]];
        return;
    }
    NSString *temporary = [manager stringWithFileSystemRepresentation:scratch length:strlen(scratch)];
    free(scratch);
    NSString *copy = [temporary stringByAppendingPathComponent:[source lastPathComponent]];
    NSString *destination = [directory stringByAppendingPathComponent:[source lastPathComponent]];
    BOOL installed = [manager copyItemAtPath:source toPath:copy error:&error] &&
        [manager linkItemAtPath:copy toPath:destination error:&error];
    [manager removeItemAtPath:temporary error:NULL];
    if (!installed) {
        [self showError:title detail:[error localizedDescription]];
        return;
    }

    NSURL *url = [NSURL fileURLWithPath:destination];
    if (!CTFontManagerRegisterFontsForURL((CFURLRef)url, kCTFontManagerScopeProcess, NULL)) {
        if ([manager removeItemAtPath:destination error:&error])
            [self showError:title detail:NSLocalizedString(@"CoreText could not register the font file.", @"")];
        else
            [self showError:title detail:[error localizedDescription]];
        return;
    }

    _reloadingFamilies = YES;
    [_sourceTable selectRowIndexes:[NSIndexSet indexSetWithIndex:FontsSourceUser] byExtendingSelection:NO];
    [_search setStringValue:@""];
    [self reloadCatalogSelecting:family];
}

- (void)removeFonts:(id)sender
{
    NSString *family = [self selectedFamily];
    if (!family || [self currentSource] == FontsSourceComputer)
        return;

    NSArray *paths = [[[_userFiles objectForKey:family] allObjects] sortedArrayUsingSelector:@selector(compare:)];
    if (![paths count])
        return;

    NSMutableArray *names = [NSMutableArray array];
    for (NSString *path in paths)
        [names addObject:[path lastPathComponent]];

    NSAlert *alert = [[NSAlert alloc] init];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Remove user fonts for %@?", @""), family]];
    [alert setInformativeText:[NSString stringWithFormat:NSLocalizedString(
        @"These files will be moved to Trash. A font collection can contain more than one family.\n\n%@", @""),
        [names componentsJoinedByString:@"\n"]]];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Move to Trash", @"")];
    NSInteger response = [alert runModal];
    [alert release];
    if (response != NSAlertSecondButtonReturn)
        return;

    NSFileManager *manager = [NSFileManager defaultManager];
    NSMutableArray *failed = [NSMutableArray array];
    for (NSString *path in paths) {
        NSURL *url = [NSURL fileURLWithPath:path];
        if (!isUserFontPath(path) || !isRegularFile(path) ||
            !CTFontManagerUnregisterFontsForURL((CFURLRef)url, kCTFontManagerScopeProcess, NULL)) {
            [failed addObject:[path lastPathComponent]];
            continue;
        }
        if (![manager trashItemAtURL:url resultingItemURL:NULL error:NULL]) {
            CTFontManagerRegisterFontsForURL((CFURLRef)url, kCTFontManagerScopeProcess, NULL);
            [failed addObject:[path lastPathComponent]];
        }
    }
    [self reloadCatalogSelecting:family];
    if ([failed count])
        [self showError:NSLocalizedString(@"Could not move some fonts to Trash", @"")
                 detail:[failed componentsJoinedByString:@"\n"]];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    _previewSize = defaultPreviewSize;
    [self buildMenu];
    _window = [PDMakeWindow(NSMakeSize(880, 560), NSMakeSize(640, 400), 0, self) retain];
    [_window setTitle:NSLocalizedString(@"Fonts", @"")];
    _sources = [[NSArray alloc] initWithObjects:NSLocalizedString(@"All", @"Font source"),
        NSLocalizedString(@"Computer", @"Font source"), NSLocalizedString(@"User", @"Font source"), nil];

    NSView *content = [_window contentView];
    NSRect bounds = [content bounds];
    NSRect headerFrame = NSMakeRect(NSMinX(bounds), NSMaxY(bounds) - PD_TOOLBAR_H,
                                    NSWidth(bounds), PD_TOOLBAR_H);

    FontsHeaderView *header = [[FontsHeaderView alloc] initWithFrame:headerFrame];
    [header setAutoresizingMask:NSViewWidthSizable | NSViewMinYMargin];
    [self buildToolbarInView:header];
    [content addSubview:header];
    [header release];

    [self buildBrowser];
    [self reloadCatalogSelecting:nil];
    [_sourceTable selectRowIndexes:[NSIndexSet indexSetWithIndex:FontsSourceAll] byExtendingSelection:NO];
    [_window makeKeyAndOrderFront:nil];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView
{
    return tableView == _sourceTable ? [_sources count] : [_visibleFamilies count];
}

- (id)tableView:(NSTableView *)tableView
    objectValueForTableColumn:(NSTableColumn *)column
                          row:(NSInteger)row
{
    NSArray *rows = tableView == _sourceTable ? _sources : _visibleFamilies;
    return [rows objectAtIndex:row];
}

- (void)tableView:(NSTableView *)tableView willDisplayCell:(id)cell
    forTableColumn:(NSTableColumn *)column row:(NSInteger)row
{
    FontsListCell *label = cell;
    [label setTextColor:[NSColor textColor]];
    if (tableView == _sourceTable) {
        NSWorkspace *workspace = [NSWorkspace sharedWorkspace];
        NSImage *icon = PDResourceImage(@"fonts-small");
        if (row == FontsSourceComputer)
            icon = [NSImage imageNamed:NSImageNameComputer] ?: [workspace iconForFile:@"/"];
        else if (row == FontsSourceUser)
            icon = [workspace iconForFile:NSHomeDirectory()];
        [label setIcon:icon];
    }
}

- (void)tableViewSelectionDidChange:(NSNotification *)note
{
    if (_reloadingFamilies)
        return;
    if ([note object] == _sourceTable)
        [self filterFamiliesSelecting:[self selectedFamily]];
    else
        [self updatePreview];
}

- (void)searchChanged:(id)sender
{
    [self filterFamiliesSelecting:[self selectedFamily]];
}

- (void)controlTextDidChange:(NSNotification *)note
{
    if ([note object] == _search)
        [self searchChanged:_search];
}

- (void)changePreviewSize:(id)sender
{
    NSString *value = [[_sizePicker stringValue]
        stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    NSScanner *scanner = [NSScanner scannerWithString:value];
    double size;

    if ([scanner scanDouble:&size] && [scanner isAtEnd] &&
        size >= 8 && size <= 144 && _previewSize != size) {
        _previewSize = size;
        [self updatePreview];
    }
    NSString *display = [NSString stringWithFormat:@"%g", _previewSize];
    if (![[_sizePicker stringValue] isEqualToString:display])
        [_sizePicker setStringValue:display];
}

- (void)windowWillClose:(NSNotification *)note
{
    [NSApp terminate:self];
}

- (void)dealloc
{
    [_search setDelegate:nil];
    [_sourceTable setDelegate:nil];
    [_familyTable setDelegate:nil];
    [_window release];
    [_sourceTable release];
    [_familyTable release];
    [_search release];
    [_sizePicker release];
    [_removeButton release];
    [_emptyLabel release];
    [_preview release];
    [_sources release];
    [_familyNames release];
    [_facesBySource release];
    [_userFiles release];
    [_visibleFamilies release];

    [super dealloc];
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSApplication *app = [NSApplication sharedApplication];
    FontsController *controller = [[FontsController alloc] init];

    [app setDelegate:controller];
    [app run];
    [controller release];
    [pool release];
    return 0;
}
