/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/NSObject.h>
#import <AppKit/NSUserInterfaceValidation.h>
#import <AppKit/NSCell.h>
#import <AppKit/NSEvent.h>

@class NSView;

@class NSMenu, NSImage, NSAttributedString;

NS_ASSUME_NONNULL_BEGIN


@interface NSMenuItem : NSObject <NSCopying, NSValidatedUserInterfaceItem> {
    NSMenu *_menu;
    NSString *_title;
    NSAttributedString *_atitle;
    id _target;
    SEL _action;
    NSString *_keyEquivalent;
    NSUInteger _keyEquivalentModifierMask;
    NSString *_mnemonic;
    NSUInteger _mnemonicLocation;
    NSMenu *_submenu;
    NSInteger _tag;
    NSInteger _indentationLevel;
    BOOL _enabled;
    BOOL _hidden;
    BOOL _alternate;
    BOOL _separator;
    NSInteger _state;
    id _representedObject;
    NSImage *_image;
    NSImage *_onStateImage;
    NSImage *_offStateImage;
    NSImage *_mixedStateImage;
    int _DBusItemID;
    NSView *_view;
}

+ (NSMenuItem *)separatorItem;

- (instancetype)initWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)keyEquivalent;

- (nullable NSMenu *)menu;
- (nullable NSMenuItem *)parentItem;
- (NSString *)title;
- (nullable NSAttributedString *)attributedTitle;
- (NSString *)mnemonic;
- (NSUInteger)mnemonicLocation;
- target;
- (nullable SEL)action;
- (NSInteger)indentationLevel;
- (NSInteger)tag;
- (NSControlStateValue)state;
- (NSString *)keyEquivalent;
// the shortcut a user set for this item in system settings, none exists here
- (NSString *)userKeyEquivalent;
- (NSEventModifierFlags)keyEquivalentModifierMask;
- (nullable NSImage *)image;
- (NSImage *)onStateImage;
- (nullable NSImage *)offStateImage;
- (NSImage *)mixedStateImage;
- (int)DBusItemID;

- representedObject;

- (BOOL)hasSubmenu;
- (nullable NSMenu *)submenu;

@property (readonly, getter=isSeparatorItem) BOOL separatorItem;
@property (getter=isEnabled) BOOL enabled;
@property (getter=isHidden) BOOL hidden;
- (BOOL)isSeparatorItem;
- (BOOL)isEnabled;
- (BOOL)isHidden;
- (BOOL)isAlternate;

- (void)setTitle:(NSString *)title;
- (void)setAttributedTitle:(NSAttributedString *)title;
- (void)setTitleWithMnemonic:(NSString *)mnemonic;
- (void)setMnemonicLocation:(NSUInteger)location;
- (void)setTarget:(id)target;
- (void)setAction:(SEL)action;
- (void)setIndentationLevel:(NSInteger)indentationLevel;
- (void)setTag:(NSInteger)tag;
- (NSString *)identifier;
- (void)setIdentifier:(NSString *)identifier;
- (void)setState:(NSControlStateValue)state;
- (void)setKeyEquivalent:(NSString *)keyEquivalent;
- (void)setKeyEquivalentModifierMask:(NSEventModifierFlags)mask;
- (void)setImage:(NSImage *)image;
- (void)setOnStateImage:(NSImage *)image;
- (void)setOffStateImage:(NSImage *)image;
- (void)setMixedStateImage:(NSImage *)image;
- (void)setRepresentedObject:(id)object;
- (void)setSubmenu:(NSMenu *)submenu;
- (void)setEnabled:(BOOL)flag;
- (void)setHidden:(BOOL)flag;
- (void)setAlternate:(BOOL)flag;
- (void)setDBusItemID:(int)tag;

- (NSString *)_keyEquivalentDescription;

- (nullable NSString *)toolTip;
-(void)setToolTip:(NSString *)toolTip;

- (nullable NSView *)view;
- (void)setView:(NSView *)view;
@property (readonly, getter=isHighlighted) BOOL highlighted;

@end


NS_ASSUME_NONNULL_END
