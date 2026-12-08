/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSResponder.h>

@class NSWindow, NSDocument;

@class NSViewController;

NS_ASSUME_NONNULL_BEGIN


@interface NSWindowController : NSResponder <NSCoding> {
    NSWindow *_window;
    NSString *_nibName;
    NSString *_nibPath;
    id _owner;
    NSDocument *_document;
    BOOL _shouldCloseDocument;
    BOOL _shouldCascadeWindows;
    NSString *_windowFrameAutosaveName;
    NSArray *_topLevelObjects;
}

- (instancetype)initWithWindow:(NSWindow *)window;
- (instancetype)initWithWindowNibName:(NSString *)nibName;
- (instancetype)initWithWindowNibName:(NSString *)nibName owner:(id)owner;
- (instancetype)initWithWindowNibPath:(NSString *)nibPath owner:(id)owner;

- (nullable NSWindow *)window;
- (void)setWindow:(NSWindow *)window;

- (BOOL)isWindowLoaded;
- (void)loadWindow;
- (void)windowWillLoad;
- (void)windowDidLoad;

- (void)showWindow:(id)sender;

- (void)setDocument:(NSDocument *)document;
- document;
- (void)setDocumentEdited:(BOOL)flag;

- (void)close;
- (BOOL)shouldCloseDocument;
- (void)setShouldCloseDocument:(BOOL)flag;

- owner;
- (NSString *)windowNibName;
- (NSString *)windowNibPath;

- (void)setShouldCascadeWindows:(BOOL)flag;
- (BOOL)shouldCascadeWindows;

- (void)setWindowFrameAutosaveName:(NSString *)name;
- (NSString *)windowFrameAutosaveName;

- (void)synchronizeWindowTitleWithDocumentName;
- (NSString *)windowTitleForDocumentDisplayName:(NSString *)displayName;

- (nullable NSViewController *)contentViewController;
-(void)setContentViewController:(NSViewController *)controller;

@end


NS_ASSUME_NONNULL_END
