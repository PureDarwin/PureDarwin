/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSPanel.h>
#import <AppKit/NSModalResponse.h>

@class NSView, NSURL, NSError, NSSavePanel;

NS_ASSUME_NONNULL_BEGIN


@protocol NSOpenSavePanelDelegate <NSObject>
@optional
- (BOOL)panel:(id)sender shouldEnableURL:(NSURL *)url;
- (BOOL)panel:(id)sender validateURL:(NSURL *)url error:(NSError * _Nullable * _Nullable)outError;
- (void)panel:(id)sender didChangeToDirectoryURL:(NSURL *)url;
- (NSString *)panel:(id)sender userEnteredFilename:(NSString *)filename confirmed:(BOOL)okFlag;
- (void)panel:(id)sender willExpand:(BOOL)expanding;
- (void)panelSelectionDidChange:(id)sender;
@end

enum {
    NSFileHandlingPanelCancelButton = NSCancelButton,
    NSFileHandlingPanelOKButton = NSOKButton,
};

@interface NSSavePanel : NSPanel {
    NSString *_dialogTitle;

    NSString *_filename;
    NSString *_directory;
    NSString *_requiredFileType;
    NSString *_message;
    NSString *_prompt;

    BOOL _treatsFilePackagesAsDirectories;
    NSView *_accessoryView;
}

+ (NSSavePanel *)savePanel;

- (nullable NSURL *)URL;
- (NSString *)filename;

- (NSModalResponse)runModalForDirectory:(NSString *)directory file:(NSString *)file;
- (NSModalResponse)runModal;

- (NSString *)directory;
- (BOOL)treatsFilePackagesAsDirectories;
- (nullable NSView *)accessoryView;

- (void)setTitle:(NSString *)title;

- (void)setDirectory:(NSString *)directory;

- (void)setRequiredFileType:(NSString *)type;
- (void)setTreatsFilePackagesAsDirectories:(BOOL)flag;

- (void)setAccessoryView:(NSView *)view;
- (BOOL)canCreateDirectories;
- (void)setCanCreateDirectories:(BOOL)value;
- (BOOL)allowsOtherFileTypes;
- (void)setAllowsOtherFileTypes:(BOOL)value;

- (void)ok:(id)sender;
- (void)cancel:(id)sender;

- (void)setMessage:(NSString *)message;
- (NSString *)message;

- (void)setPrompt:(NSString *)message;
- (NSString *)prompt;

- (void)beginSheetForDirectory:(NSString *)path
                          file:(NSString *)name
                modalForWindow:(NSWindow *)docWindow
                 modalDelegate:(id)modalDelegate
                didEndSelector:(SEL)didEndSelector
                   contextInfo:(void *)contextInfo;
@end


NS_ASSUME_NONNULL_END
