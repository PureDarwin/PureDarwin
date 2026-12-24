/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSPanel.h>
#import <AppKit/NSAlert.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSApplication.h>
#import <CoreGraphics/CGWindow.h>

@implementation NSPanel

+(BOOL)hasMainMenuForStyleMask:(NSUInteger)styleMask {
    return NO;
}

-initWithContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask backing:(NSBackingStoreType)backing defer:(BOOL)defer {
   [super initWithContentRect:contentRect styleMask:styleMask backing:backing defer:defer];
	if ((styleMask & NSUtilityWindowMask) ||
		(styleMask & NSDocModalWindowMask)) {
		_level = NSFloatingWindowLevel; // We want these panels to be above normal windows - so they don't get lost!
	} else {
		_level = NSNormalWindowLevel;
	}
   _releaseWhenClosed=NO;
   return self;
}

-(BOOL)canBecomeMainWindow {
   return NO;
}

-(void)becomeMainWindow {
   if([self canBecomeMainWindow])
    [super becomeMainWindow];
}

-(BOOL)worksWhenModal {
   return _worksWhenModal;
}

/* A panel takes key status without needing a title bar, which is what
   separates it from a plain borderless window: inheriting NSWindow's
   titled-or-resizable rule leaves a borderless panel unable to ever be key,
   so anything it contains can never receive a keystroke. */
-(BOOL)canBecomeKeyWindow {
   return YES;
}

-(BOOL)becomesKeyOnlyIfNeeded {
   return _becomesKeyOnlyIfNeeded;
}

-(BOOL)isFloatingPanel {
   return _isFloatingPanel;
}

-(void)setWorksWhenModal:(BOOL)flag {
   _worksWhenModal=flag;
}

-(void)setBecomesKeyOnlyIfNeeded:(BOOL)flag {
   _becomesKeyOnlyIfNeeded=flag;
}

-(void)setFloatingPanel:(BOOL)flag {
   _isFloatingPanel=flag;
}

@end

// The legacy alert functions build an NSAlert so they look like every other alert.
// Buttons are added default, alternate, other; a nil default title means OK.
static NSAlert *legacyAlert(NSAlertStyle style,NSString *title,NSString *message,NSString *defaultButton,NSString *alternateButton,NSString *otherButton) {
   NSAlert *alert=[[[NSAlert alloc] init] autorelease];

   [alert setAlertStyle:style];
   [alert setMessageText:(title!=nil)?title:@""];
   [alert setInformativeText:(message!=nil)?message:@""];
   if(defaultButton==nil)
    defaultButton=NSLocalizedStringFromTableInBundle(@"OK", nil, [NSBundle bundleForClass:[NSAlert class]], @"Default button title for NSAlert");
   [[alert addButtonWithTitle:defaultButton] setKeyEquivalent:@"\r"];
   if(alternateButton!=nil)
    [alert addButtonWithTitle:alternateButton];
   if(otherButton!=nil)
    [alert addButtonWithTitle:otherButton];
   return alert;
}

// NSAlertFirstButtonReturn and the next two map to the legacy default, alternate and other codes
static int legacyReturn(NSAlert *alert,NSInteger code) {
   NSInteger index=code-NSAlertFirstButtonReturn;

   if(index==0)
    return NSAlertDefaultReturn;
   if(index==1)
    return ([[alert buttons] count]==2 || [[alert buttons] count]==3) ? NSAlertAlternateReturn : NSAlertErrorReturn;
   if(index==2)
    return NSAlertOtherReturn;
   return NSAlertErrorReturn;
}

static int runLegacyAlert(NSAlertStyle style,NSString *title,NSString *message,NSString *defaultButton,NSString *alternateButton,NSString *otherButton) {
   NSAlert *alert=legacyAlert(style,title,message,defaultButton,alternateButton,otherButton);

   return legacyReturn(alert,[alert runModal]);
}

NSInteger NSRunAlertPanel(NSString *title, NSString *format, NSString *defaultButton, NSString *alternateButton, NSString *otherButton, ...) {
   va_list   arguments;
   NSString *message;

   va_start(arguments,otherButton);
   message=(format!=nil)?[[[NSString alloc] initWithFormat:format arguments:arguments] autorelease]:nil;
   va_end(arguments);
   return runLegacyAlert(NSWarningAlertStyle,title,message,defaultButton,alternateButton,otherButton);
}

NSInteger NSRunInformationalAlertPanel(NSString *title, NSString *msgFormat, NSString *defaultButton, NSString *alternateButton, NSString *otherButton, ...) {
   va_list   arguments;
   NSString *message;

   va_start(arguments,otherButton);
   message=(msgFormat!=nil)?[[[NSString alloc] initWithFormat:msgFormat arguments:arguments] autorelease]:nil;
   va_end(arguments);
   return runLegacyAlert(NSInformationalAlertStyle,title,message,defaultButton,alternateButton,otherButton);
}

NSInteger NSRunCriticalAlertPanel(NSString *title, NSString *msgFormat, NSString *defaultButton, NSString *alternateButton, NSString *otherButton, ...) {
   va_list   arguments;
   NSString *message;

   va_start(arguments,otherButton);
   message=(msgFormat!=nil)?[[[NSString alloc] initWithFormat:msgFormat arguments:arguments] autorelease]:nil;
   va_end(arguments);
   return runLegacyAlert(NSCriticalAlertStyle,title,message,defaultButton,alternateButton,otherButton);
}

// keeps the legacy sheet contract: the delegate gets the sheet window and a legacy return code,
// didEnd first, then didDismiss once the sheet is off screen
@interface NSLegacyAlertSheet : NSObject {
   id    _delegate;
   SEL   _didEnd;
   SEL   _didDismiss;
}
@end

@implementation NSLegacyAlertSheet

-initWithDelegate:delegate didEnd:(SEL)didEnd didDismiss:(SEL)didDismiss {
   [super init];
   _delegate=delegate;
   _didEnd=didEnd;
   _didDismiss=didDismiss;
   return self;
}

-(void)alertDidEnd:(NSAlert *)alert returnCode:(NSInteger)returnCode contextInfo:(void *)contextInfo {
   typedef void (*sheetEnd)(id,SEL,NSWindow *,NSInteger,void *);
   NSWindow *sheet=[alert window];
   int       code=legacyReturn(alert,returnCode);

   if(_didEnd!=NULL && [_delegate respondsToSelector:_didEnd])
    ((sheetEnd)[_delegate methodForSelector:_didEnd])(_delegate,_didEnd,sheet,code,contextInfo);
   [sheet orderOut:nil];
   if(_didDismiss!=NULL && [_delegate respondsToSelector:_didDismiss])
    ((sheetEnd)[_delegate methodForSelector:_didDismiss])(_delegate,_didDismiss,sheet,code,contextInfo);
   [self release];
}

@end

static void beginLegacySheet(NSAlertStyle style,NSString *title,NSString *defaultButton,NSString *alternateButton,NSString *otherButton,NSWindow *window,id modalDelegate,SEL didEndSelector,SEL didDismissSelector,void *contextInfo,NSString *message) {
   NSAlert            *alert=legacyAlert(style,title,message,defaultButton,alternateButton,otherButton);
   NSLegacyAlertSheet *helper=[[NSLegacyAlertSheet alloc] initWithDelegate:modalDelegate didEnd:didEndSelector didDismiss:didDismissSelector];

   if(window==nil){
    [helper alertDidEnd:alert returnCode:[alert runModal] contextInfo:contextInfo];
    return;
   }
   [alert beginSheetModalForWindow:window modalDelegate:helper didEndSelector:@selector(alertDidEnd:returnCode:contextInfo:) contextInfo:contextInfo];
}

void NSBeginAlertSheet(NSString *title,NSString *defaultButton,NSString *alternateButton,NSString *otherButton,NSWindow *window, id modalDelegate,SEL didEndSelector,SEL didDismissSelector,void *contextInfo,NSString *format,...) {
   va_list   arguments;
   NSString *message;

   va_start(arguments,format);
   message=(format!=nil)?[[[NSString alloc] initWithFormat:format arguments:arguments] autorelease]:nil;
   va_end(arguments);
   beginLegacySheet(NSWarningAlertStyle,title,defaultButton,alternateButton,otherButton,window,modalDelegate,didEndSelector,didDismissSelector,contextInfo,message);
}

void NSBeginCriticalAlertSheet(NSString *title,NSString *defaultButton,NSString *alternateButton,NSString *otherButton,NSWindow *window, id modalDelegate,SEL didEndSelector,SEL didDismissSelector,void *contextInfo,NSString *format,...) {
   va_list   arguments;
   NSString *message;

   va_start(arguments,format);
   message=(format!=nil)?[[[NSString alloc] initWithFormat:format arguments:arguments] autorelease]:nil;
   va_end(arguments);
   beginLegacySheet(NSCriticalAlertStyle,title,defaultButton,alternateButton,otherButton,window,modalDelegate,didEndSelector,didDismissSelector,contextInfo,message);
}

void NSBeginInformationalAlertSheet(NSString *title,NSString *defaultButton,NSString *alternateButton,NSString *otherButton,NSWindow *window, id modalDelegate,SEL didEndSelector,SEL didDismissSelector,void *contextInfo,NSString *format,...) {
   va_list   arguments;
   NSString *message;

   va_start(arguments,format);
   message=(format!=nil)?[[[NSString alloc] initWithFormat:format arguments:arguments] autorelease]:nil;
   va_end(arguments);
   beginLegacySheet(NSInformationalAlertStyle,title,defaultButton,alternateButton,otherButton,window,modalDelegate,didEndSelector,didDismissSelector,contextInfo,message);
}
