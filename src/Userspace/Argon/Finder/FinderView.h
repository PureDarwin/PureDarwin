/*
 * FinderView.h - one Finder window's contents: sidebar, toolbar, icon grid and status bar.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>

@class FinderView;

@protocol FinderViewDelegate
- (void)finderView:(FinderView *)view didChangePath:(NSString *)path;
- (void)finderView:(FinderView *)view openApplication:(NSString *)path;
- (void)finderView:(FinderView *)view openFolder:(NSString *)path;
@end

// the View menu's choice to list names that start with a dot
BOOL FinderShowsHidden(void);

@interface FinderView : NSView {
    NSString *_path;
    NSArray *_entries;
    NSMutableIndexSet *_selection;
    NSMutableArray *_back;
    NSMutableArray *_forward;
    NSArray *_places;
    NSArray *_volumes;
    NSTimer *_volumeTimer;
    BOOL _sidebarHidden;
    BOOL _mayDrag;
    NSPoint _dragStart;
    CGFloat _scroll;
    id<FinderViewDelegate> _delegate;
}
- (instancetype)initWithFrame:(NSRect)frame path:(NSString *)path delegate:(id<FinderViewDelegate>)delegate;
- (NSString *)path;
- (void)goToPath:(NSString *)path;
- (BOOL)sidebarHidden;

- (IBAction)goBack:(id)sender;
- (IBAction)goForward:(id)sender;
- (IBAction)goEnclosingFolder:(id)sender;
- (IBAction)goToPlace:(id)sender;
- (IBAction)openSelection:(id)sender;
- (IBAction)newFolder:(id)sender;
- (IBAction)toggleSidebar:(id)sender;
- (IBAction)moveToTrash:(id)sender;
- (IBAction)deleteImmediately:(id)sender;
- (IBAction)putBack:(id)sender;
- (IBAction)renameSelection:(id)sender;
- (IBAction)duplicate:(id)sender;
- (IBAction)makeAlias:(id)sender;
- (IBAction)copy:(id)sender;
- (IBAction)paste:(id)sender;
- (IBAction)moveItemsHere:(id)sender;
- (IBAction)getInfo:(id)sender;
- (IBAction)eject:(id)sender;
- (void)reload;
- (void)reloadSelecting:(NSArray *)paths;
@end

// the desktop: the Desktop folder's items and the disks, drawn over the desktop picture
@interface FinderDesktopView : FinderView {
    NSMutableDictionary *_positions;
    NSMutableDictionary *_slots;
    NSImage *_picture;
    NSString *_pictureName;
    NSColor *_pictureColor;
    int _pictureMode;
    NSString *_prefState;
    NSPoint _bandStart;
    NSRect _band;
    BOOL _banding;
    NSArray *_laidOut;
    NSSize _laidOutSize;
    NSPoint _dropPoint;
    BOOL _haveDrop;
    NSArray *_moved;
}
- (instancetype)initWithFrame:(NSRect)frame delegate:(id<FinderViewDelegate>)delegate;
- (IBAction)cleanUp:(id)sender;
- (IBAction)sortBy:(id)sender;
- (IBAction)changeDesktopBackground:(id)sender;
@end

// Finder's own preferences, read fresh so Settings and the Finder settings window agree
id FinderPref(NSString *key);
void FinderSetPref(NSString *key, id value);

// the Trash every Finder window shares, made on first use
NSString *FinderTrashPath(void);
// shows an alert for a failed file operation, the error says why
void FinderShowError(NSWindow *window, NSString *message, NSError *error);
// runs an alert as a sheet on window, done gets the button
void FinderRunSheet(NSAlert *alert, NSWindow *window, void (^done)(NSInteger code));
