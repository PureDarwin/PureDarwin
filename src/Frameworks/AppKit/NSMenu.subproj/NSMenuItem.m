/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

// Original - Christopher Lloyd <cjwl@objc.net>
#import <AppKit/NSMenuItem.h>
#import <objc/runtime.h>
#import <string.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSEvent.h>
#import <Foundation/NSKeyedArchiver.h>

// the WebAssembly build maps these to argon_storeWeak with macros
#ifndef objc_storeWeak
OBJC_EXPORT id objc_storeWeak(id *location, id obj);
OBJC_EXPORT id objc_storeWeakOrNil(id *location, id obj);
#endif

@implementation NSMenuItem

+(NSMenuItem *)separatorItem {
   NSMenuItem *item=[[[self alloc] initWithTitle:@"" action:NULL keyEquivalent:@""] autorelease];

   item->_separator=YES;
   return item;
}

-(void)encodeWithCoder:(NSCoder *)coder {
   [coder encodeObject:_title forKey:@"NSTitle"];
   [coder encodeObject:_keyEquivalent forKey:@"NSKeyEquiv"];
   [coder encodeInt:_keyEquivalentModifierMask forKey:@"NSKeyEquivModMask"];
   [coder encodeObject:_submenu forKey:@"NSSubmenu"];
   [coder encodeInteger:_tag forKey:@"NSTag"];
   [coder encodeObject: NSStringFromSelector(_action) forKey: @"NSAction"];
   [coder encodeObject: _target forKey: @"NSTarget"];
   [coder encodeObject:_image forKey: @"NSImage"];
   [coder encodeBool:_hidden forKey: @"NSIsHidden"];
   if(_separator)
    [coder encodeBool:YES forKey:@"NSIsSeparator"];
}

-initWithCoder:(NSCoder *)coder {
   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    NSString          *title=[keyed decodeObjectForKey:@"NSTitle"];
    NSString          *keyEquivalent=[keyed decodeObjectForKey:@"NSKeyEquiv"];

    SEL action = NULL;
    NSString *actionString = [coder decodeObjectForKey: @"NSAction"];
    if (actionString) {
        action = NSSelectorFromString(actionString);
    }
    [self initWithTitle:title action:action keyEquivalent:keyEquivalent];
    id target = [coder decodeObjectForKey: @"NSTarget"];
    [self setTarget: target];

    [self setKeyEquivalentModifierMask:[keyed decodeIntForKey:@"NSKeyEquivModMask"]];
    [self setSubmenu:[keyed decodeObjectForKey:@"NSSubmenu"]];
    _tag=[keyed decodeIntegerForKey:@"NSTag"];
    _hidden = [keyed decodeBoolForKey:@"NSIsHidden"];
    _image = [[coder decodeObjectForKey:@"NSImage"] retain];
   if([keyed decodeBoolForKey:@"NSIsSeparator"]){
     _separator=YES;
    }
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not initWithCoder:%@",[self class],[coder class]];
   }

   return self;
}

-initWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)keyEquivalent {
    _title= [title copy];
   _target=nil;
   _action=action;
   _keyEquivalent=[keyEquivalent copy];
   /* Cocoa defaults this to Command; leaving it clear means performKeyEquivalent:
      compares 0 against the event's NSCommandKeyMask and never matches. */
   _keyEquivalentModifierMask=NSCommandKeyMask;
   _mnemonic=@"";
   _mnemonicLocation=0;
   _submenu=nil;
   _tag=-1;
   _indentationLevel = 0;
   _enabled=YES;
   _hidden=NO;

   return self;
}

// kept for the caller, the menu bar process draws items from their titles
-(NSView *)view {
   return _view;
}

-(void)setView:(NSView *)view {
   [view retain];
   [_view release];
   _view=view;
}

-(void)dealloc {
   objc_storeWeak(&_target, nil);
   [_view release];
    [_title release];
   [_atitle release];
   [_keyEquivalent release];
   [_submenu release];
   [_image release];
   [_onStateImage release];
   [_mixedStateImage release];
   [_offStateImage release];
   [_representedObject release];
   [super dealloc];
}

-copyWithZone:(NSZone *)zone {
    // only NSMenuItem ivars are copied, subclass ivars such as C++ members stay zeroed
    NSMenuItem *copy=[[self class] allocWithZone:zone];
    memcpy((char *)copy+sizeof(Class),(char *)self+sizeof(Class),class_getInstanceSize([NSMenuItem class])-sizeof(Class));

    copy->_title=[_title copyWithZone:zone];
    copy->_atitle=[_atitle copyWithZone:zone];
    copy->_submenu=[_submenu copyWithZone:zone];
    copy->_keyEquivalent=[_keyEquivalent copyWithZone:zone];;
    copy->_image=[_image retain];
    copy->_onStateImage=[_onStateImage retain];
    copy->_mixedStateImage=[_mixedStateImage retain];
    copy->_offStateImage=[_offStateImage retain];
    copy->_representedObject=[_representedObject retain];
    copy->_view=[_view retain];
    copy->_target=nil;
    [copy setTarget:_target];
    return copy;
}

-(NSMenu *)menu {
   return _menu;
}

-(void)_setMenu:(NSMenu *)menu {
   _menu=menu;
   _submenu.supermenu=menu;
}

-(NSString *)title {
   return _title!=nil ? _title : @"";
}

-(NSAttributedString *)attributedTitle {
   return _atitle;
}

-(NSString *)mnemonic {
   return _mnemonic;
}

-(NSUInteger)mnemonicLocation {
   return _mnemonicLocation;
}

-(id)target {
   return _target;
}

-(SEL)action {
   return _action;
}

-(NSInteger)indentationLevel
{
    return _indentationLevel;
}

-(NSInteger)tag {
   return _tag;
}

-(NSControlStateValue)state {
    return _state;
}

-(NSString *)userKeyEquivalent {
   return @"";
}

-(NSString *)keyEquivalent {
   return _keyEquivalent!=nil ? _keyEquivalent : @"";
}

-(NSEventModifierFlags)keyEquivalentModifierMask {
   return _keyEquivalentModifierMask;
}

-(NSImage *)image {
    return _image;
}

-(NSImage *)onStateImage {
    return _onStateImage;
}

-(NSImage *)offStateImage {
    return _offStateImage;
}

-(NSImage *)mixedStateImage {
    return _mixedStateImage;
}

-(id)representedObject {
    return _representedObject;
}

-(BOOL)hasSubmenu {
   return (_submenu!=nil)?YES:NO;
}

-(NSMenu *)submenu {
   return _submenu;
}

-(BOOL)isSeparatorItem {
   // apps set titles on separators too, SWT does, which leaves them separators
   return _separator;
}

-(BOOL)isEnabled {
   return _enabled;
}

// an item shown in place of the one before it while its modifier keys are held
-(BOOL)isAlternate {
   return _alternate;
}

-(BOOL)isHidden {
    return _hidden;
}

-(void)setTitle:(NSString *)title {
    // menu delegates set the same titles on every update, only a real change goes out to the menu bar
    if(title==_title || [title isEqualToString:_title])
     return;
    title=[title copy];
    [_title release];
    _title=title;
    [[self menu] itemChanged:self];
}

-(void)setAttributedTitle:(NSAttributedString *)title {
   title=[title copy];
   [_atitle release];
   _atitle=title;
    [self setTitle: [title string]];
}

-(void)setTitleWithMnemonic:(NSString *)mnemonic {
   mnemonic=[mnemonic copy];
   [_mnemonic release];
   _mnemonic=mnemonic;
}

-(void)setMnemonicLocation:(NSUInteger)location {
   _mnemonicLocation=location;
}

-(void)setTarget:(id)target {
   if (target == nil || objc_storeWeakOrNil(&_target, target) == nil) {
      objc_storeWeak(&_target, nil);
      _target=target;
   }
}

-(void)setAction:(SEL)action {
   _action=action;
}

-(void)setIndentationLevel:(NSInteger)indentationLevel
{
    _indentationLevel = indentationLevel;
}

// NSUserInterfaceItemIdentification, kept beside the item so subclasses keep their ivar layout
static char identifierKey;

-(NSString *)identifier {
   return objc_getAssociatedObject(self,&identifierKey);
}

-(void)setIdentifier:(NSString *)identifier {
   objc_setAssociatedObject(self,&identifierKey,identifier,OBJC_ASSOCIATION_COPY);
}

-(void)setTag:(NSInteger)tag {
   _tag=tag;
}

-(void)setState:(NSControlStateValue)state {
    if(_state==state)
        return;
    _state = state;
    [[self menu] itemChanged:self];
}

-(void)setKeyEquivalent:(NSString *)keyEquivalent {
   keyEquivalent=[keyEquivalent copy];
   [_keyEquivalent release];
   _keyEquivalent=keyEquivalent;
}

-(void)setKeyEquivalentModifierMask:(NSEventModifierFlags)mask {
   _keyEquivalentModifierMask=mask;
}

-(void)setImage:(NSImage *)image {
   image=[image retain];
    [_image release];
    _image = image;
}

-(void)setOnStateImage:(NSImage *)image {
    [_onStateImage release];
    _onStateImage = [image retain];
}

-(void)setOffStateImage:(NSImage *)image {
    [_offStateImage release];
    _offStateImage = [image retain];
}

-(void)setMixedStateImage:(NSImage *)image {
    [_mixedStateImage release];
    _mixedStateImage = [image retain];
}

-(void)setRepresentedObject:(id)object {
    [_representedObject release];
    _representedObject = [object retain];
}

-(void)setSubmenu:(NSMenu *)submenu {
    submenu=[submenu retain];
   [_submenu release];
   _submenu=submenu;
    [submenu setSupermenu:_menu];
}

-(void)setEnabled:(BOOL)flag {
   if(_enabled==flag)
    return;
   _enabled=flag;
   [[self menu] itemChanged:self];
}

-(void)setAlternate:(BOOL)flag {
   _alternate=flag;
}

-(void)setHidden:(BOOL)flag {
   if(_hidden==flag)
    return;
   _hidden=flag;
   [[self menu] itemChanged:self];
}

+(NSDictionary *)keyNames {
   static NSDictionary *shared=nil;

   if(shared==nil){
    NSBundle *bundle=[NSBundle bundleForClass:self];
    NSString *path=[bundle pathForResource:@"NSMenu" ofType:@"plist"];

    shared=[[NSDictionary alloc] initWithContentsOfFile:path];
   }

   return shared;
}

-(NSString *)_scanModifierMapFor:(NSString *)key longForm:(BOOL)longForm {
   NSDictionary *modmap=[[NSUserDefaults standardUserDefaults]
      dictionaryForKey:@"NSModifierFlagMapping"];

   if([[modmap objectForKey:@"LeftControl"] isEqual:key])
    return longForm?@"LCtrl+":@"Ctrl+";
   else if([[modmap objectForKey:@"LeftAlt"] isEqual:key])
    return longForm?@"LAlt+":@"Alt+";
   else if([[modmap objectForKey:@"RightAlt"] isEqual:key])
    return longForm?@"RAlt+":@"Alt+";
   else if([[modmap objectForKey:@"RightControl"] isEqual:key])
    return longForm?@"RCtrl+":@"Ctrl+";
   else {
    if([key isEqualToString:@"Alt"]){
     if([[modmap objectForKey:@"LeftAlt"] length]==0)
      return longForm?@"LAlt+":@"Alt+";

     if([[modmap objectForKey:@"RightAlt"] length]==0)
      return longForm?@"RAlt+":@"Alt+";
    }
    return nil;
   }
}

-(NSString *)_keyEquivalentDescription {
   NSString     *result=@"";
   NSString     *uppercaseKey=[_keyEquivalent uppercaseString];
   NSString     *lowercaseKey=[_keyEquivalent lowercaseString];
   NSDictionary *keyNames=[[self class] keyNames];
   NSString     *keyName;
   NSString     *command=nil,*alt=nil;
   if(![_keyEquivalent isEqualToString:lowercaseKey]) // [key isEqualToString:uppercaseKey] doesn't work for numbers
    result=@"Shift+";

   if(_keyEquivalentModifierMask&NSCommandKeyMask)
    if((command=[self _scanModifierMapFor:@"Command" longForm:NO])==nil)
     return @"";

   if(_keyEquivalentModifierMask&NSAlternateKeyMask)
    if((alt=[self _scanModifierMapFor:@"Alt" longForm:NO])==nil)
     return @"";

   if([command isEqualToString:alt]){
    command=[self _scanModifierMapFor:@"Command" longForm:YES];
    alt=[self _scanModifierMapFor:@"Alt" longForm:YES];
   }

   if(command!=nil)
    result=[result stringByAppendingString:command];
   if(alt!=nil)
    result=[result stringByAppendingString:alt];

   if((keyName=[keyNames objectForKey:_keyEquivalent])==nil)
    keyName=uppercaseKey;

   result=[result stringByAppendingString:keyName];

   return result;
}

-(int)DBusItemID {
    return _DBusItemID;
}

-(void)setDBusItemID:(int)tag {
    _DBusItemID = tag;
}

-(NSString *)description {
    return [NSString stringWithFormat:@"<%@[0x%x]: title: %@ action: %@ hasSubmenu: %@>",
        [self class],self,[self title],NSStringFromSelector(_action),([self hasSubmenu] ? @"YES" : @"NO")];
}

// menus draw no tool tips here, the text is kept for the getter
-(NSString *)toolTip {
   return objc_getAssociatedObject(self,@selector(toolTip));
}

-(void)setToolTip:(NSString *)toolTip {
   objc_setAssociatedObject(self,@selector(toolTip),toolTip,OBJC_ASSOCIATION_COPY);
}

- (BOOL)isHighlighted {
    return NO;
}

-(NSMenuItem *)parentItem {
   NSMenu *supermenu = [_menu supermenu];
   if (supermenu == nil)
      return nil;
   NSInteger idx = [supermenu indexOfItemWithSubmenu:_menu];
   return idx >= 0 ? [supermenu itemAtIndex:idx] : nil;
}

@end
