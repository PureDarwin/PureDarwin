/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
                 2009 Markus Hitter <mah@jump-ing.de>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <sys/param.h>
#import <AppKit/NSAlert.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSRaise.h>
#import <Foundation/NSDictionary.h>
#import <AppKit/NSStringDrawer.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSPanel.h>
#import <AppKit/NSWindow-Private.h>
#import <AppKit/NSImageView.h>
#import <AppKit/NSTextField.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSParagraphStyle.h>
#import <AppKit/NSInterfaceTheme.h>

extern NSImage *PDMissingApplicationIcon(void);
extern NSImage *PDCautionBadge(void);

@implementation NSAlert

/*
 NSWarningAlertStyle - app icon
 NSInformationalAlertStyle - app icon
 NSCriticalAlertStyle - large yellow /!\ triangle w/ small app icon
 */

-init {
   _style=NSWarningAlertStyle;
   _icon=nil;
   _messageText=[NSLocalizedStringFromTableInBundle(@"Alert", nil, [NSBundle bundleForClass: [NSAlert class]], @"Default message text for NSAlert") copy];
   _informativeText=@"";
   _accessoryView=nil;
   _showsHelp=NO;
   _showsSuppressionButton=NO;
   _helpAnchor=nil;
   _buttons=[NSMutableArray new];
   _window=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,10,10) styleMask:NSTitledWindowMask|NSFullSizeContentViewWindowMask backing:NSBackingStoreBuffered defer:NO];
   // no title bar, the content fills the window and its background moves it
   [_window setTitleVisibility:NSWindowTitleHidden];
   [_window setTitlebarAppearsTransparent:YES];
   [_window setMovableByWindowBackground:YES];
   _suppressionButton=[[NSButton alloc] init];
    [_suppressionButton setButtonType:NSSwitchButton];
   [_suppressionButton setTitle:NSLocalizedStringFromTableInBundle(@"Do not show this message again", nil, [NSBundle bundleForClass: [NSAlert class]], @"Default NSAlert supression button title")];
   _needsLayout=YES;
   return self;
}

-(void)dealloc {
   [_icon release];
   [_messageText release];
   [_informativeText release];
   [_accessoryView release];
   [_helpAnchor release];
   [_buttons release];
   [_suppressionButton release];
   [_window release];
   [super dealloc];
}

+(NSAlert *)alertWithError:(NSError *)error {
   NSArray  *titles=[error localizedRecoveryOptions];
   NSString *defaultTitle=([titles count]>0)?[titles objectAtIndex:0]:nil;
   NSString *alternateTitle=([titles count]>1)?[titles objectAtIndex:1]:nil;
   NSString *otherTitle=([titles count]>2)?[titles objectAtIndex:2]:nil;

   NSAlert *result=[[[self alloc] init] autorelease];

   [result setMessageText:[error localizedDescription]];
   [result setInformativeText:[error localizedRecoverySuggestion]];
   NSInteger i,count=[titles count];
   for(i=0;i<count;i++)
    [result addButtonWithTitle:[titles objectAtIndex:i]];

   return result;
}

+(NSAlert *)alertWithMessageText:(NSString *)messageText defaultButton:(NSString *)defaultTitle alternateButton:(NSString *)alternateTitle otherButton:(NSString *)otherTitle informativeTextWithFormat:(NSString *)format,... {
   va_list          arguments;
   NSString        *informativeText;

   va_start(arguments,format);

   informativeText=[[[NSString alloc] initWithFormat:format arguments:arguments] autorelease];

   NSAlert *result=[[[self alloc] init] autorelease];

   [result setMessageText:messageText];
   [result setInformativeText:informativeText];
   if(defaultTitle==nil)
    defaultTitle=NSLocalizedStringFromTableInBundle(@"OK", nil, [NSBundle bundleForClass: [NSAlert class]], @"Default button title for NSAlert");
   [result addButtonWithTitle:defaultTitle];
   if(alternateTitle!=nil)
    [result addButtonWithTitle:alternateTitle];
   if(otherTitle!=nil)
    [result addButtonWithTitle:otherTitle];

   return result;
}


-delegate {
   return _delegate;
}

-(NSAlertStyle)alertStyle {
   return _style;
}

-(NSImage *)icon {
   return _icon;
}

-(NSString *)messageText {
   return _messageText;
}

-(NSString *)informativeText {
   return _informativeText;
}

-(NSView *)accessoryView {
   return _accessoryView;
}

-(BOOL)showsHelp {
   return _showsHelp;
}

-(BOOL)showsSuppressionButton {
   return _showsSuppressionButton;
}

-(NSString *)helpAnchor {
   return _helpAnchor;
}

-(NSArray *)buttons {
   return _buttons;
}

-(NSButton *)suppressionButton {
   return _suppressionButton;
}

-window {
   return _window;
}

-(void)setDelegate:delegate {
   _delegate=delegate;
}

-(void)setAlertStyle:(NSAlertStyle)style {
   _style=style;
   _needsLayout=YES;
}

-(void)setIcon:(NSImage *)icon {
   icon=[icon copy];
   [_icon release];
   _icon=icon;
   _needsLayout=YES;
}

-(void)setMessageText:(NSString *)string {
   string=[string copy];
   [_messageText release];
   _messageText=string;
   _needsLayout=YES;
}

-(void)setInformativeText:(NSString *)string {
   string=[string copy];
   [_informativeText release];
   _informativeText=string;
   _needsLayout=YES;
}

-(void)setAccessoryView:(NSView *)value {
   value=[value retain];

   [_accessoryView removeFromSuperview];
   [_accessoryView release];
   _accessoryView=value;

   // We must add it as a subview here such that a makeFirstResponder: immediately after
   // works properly by setting up the field editor
   [[_window contentView] addSubview:_accessoryView];

   _needsLayout=YES;
}

-(void)setShowsHelp:(BOOL)flag {
   _showsHelp=flag;
   _needsLayout=YES;
}

-(void)setShowsSuppressionButton:(BOOL)value {
   _showsSuppressionButton=value;
   _needsLayout=YES;
}

-(void)setHelpAnchor:(NSString *)anchor {
   anchor=[anchor copy];
   [_helpAnchor release];
   _helpAnchor=anchor;
   _needsLayout=YES;
}

-(NSButton *)addButtonWithTitle:(NSString *)title {
   NSButton *result=[[NSButton alloc] init];
   [result setTitle:title];
   [result setTarget:self];
   [result setAction:@selector(_alertButton:)];
   [result setTag:NSAlertFirstButtonReturn+[_buttons count]];
   if([title caseInsensitiveCompare:NSLocalizedStringFromTableInBundle(@"Cancel", nil, [NSBundle bundleForClass: [NSAlert class]], @"Cancel button title")]==NSOrderedSame)
    [result setKeyEquivalent:@"\033"];
   [_buttons addObject:result];
   _needsLayout=YES;
   return result;
}

// the icon of the running application, the generic application icon when it has none
-(NSImage *)_applicationIcon {
   NSImage  *image=[NSApp applicationIconImage];
   NSBundle *bundle=[NSBundle mainBundle];
   NSString *name=[[bundle infoDictionary] objectForKey:@"CFBundleIconFile"];

   if((image==nil || image==PDMissingApplicationIcon()) && [name length]>0){
    NSString *path=[bundle pathForResource:[name stringByDeletingPathExtension] ofType:([[name pathExtension] length]>0)?[name pathExtension]:@"icns"];

    if(path!=nil)
     image=[[[NSImage alloc] initWithContentsOfFile:path] autorelease];
   }
   if(image==nil)
    image=PDMissingApplicationIcon();

   return image;
}

-(void)layout {
// The panel is a fixed 260 pt column, centred: icon, message, informative text,
// accessory, suppression checkbox, then the buttons stacked full width.
#define PANEL_WIDTH 260.
#define SIDE_MARGIN 16.
#define TEXT_WIDTH 200.
#define ICON_TOP 22.
#define ICON_SIDE 64.
#define ICON_MESSAGE_GAP 19.
#define INTERTEXT_GAP 10.
#define TEXT_BUTTON_GAP 16.
#define ACCESSORY_GAP 14.
#define BUTTON_HEIGHT 28.
#define BUTTON_GAP 6.
#define CANCEL_GAP 16.
#define BOTTOM_MARGIN 15.
// A NSTextField adds a small margin around the text.
#define TEXTFIELD_MARGIN 2.
// where a checkbox title starts
#define SUPPRESSION_TITLE_INSET 22.

   NSStringDrawer *drawer=[NSStringDrawer sharedStringDrawer];
   NSMutableParagraphStyle *centered=[[[NSMutableParagraphStyle alloc] init] autorelease];
   [centered setAlignment:NSCenterTextAlignment];
   NSDictionary *messageAttributes=[NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:13],NSFontAttributeName,centered,NSParagraphStyleAttributeName,nil];
   NSDictionary *informativeAttributes=[NSDictionary dictionaryWithObjectsAndKeys:[NSFont systemFontOfSize:11],NSFontAttributeName,centered,NSParagraphStyleAttributeName,nil];
   NSSize textSize=NSMakeSize(TEXT_WIDTH,NSStringDrawerLargeDimension);
   NSSize messageSize=NSZeroSize,informativeSize=NSZeroSize;
   NSSize accessorySize=(_accessoryView!=nil)?[_accessoryView frame].size:NSZeroSize;
   NSSize suppressionSize=NSZeroSize;
   BOOL   hasMessage=[_messageText length]>0,hasInformative=[_informativeText length]>0;
   NSInteger    i,count=[_buttons count];
   NSMutableArray *order=[NSMutableArray array];
   NSButton *cancel=nil;
   float  y,height,messageWidth=TEXT_WIDTH;

   // the Cancel button goes last, the others keep the order they were added in
   for(i=0;i<count;i++){
    NSButton *button=[_buttons objectAtIndex:i];

    if(i>0 && cancel==nil && [[button title] caseInsensitiveCompare:NSLocalizedStringFromTableInBundle(@"Cancel", nil, [NSBundle bundleForClass: [NSAlert class]], @"Cancel button title")]==NSOrderedSame)
     cancel=button;
    else
     [order addObject:button];
   }
   if(cancel!=nil)
    [order addObject:cancel];

   if(hasMessage){
    NSSize narrower;
    float  width;

    messageSize=[drawer sizeOfString:_messageText withAttributes:messageAttributes inSize:textSize];
    // a message on several lines is balanced: as narrow as keeps the line count, down to 70 percent
    for(width=TEXT_WIDTH-4;width>=TEXT_WIDTH*.7 && messageSize.height>20;width-=4){
     narrower=[drawer sizeOfString:_messageText withAttributes:messageAttributes inSize:NSMakeSize(width,NSStringDrawerLargeDimension)];
     if(narrower.height>messageSize.height)
      break;
     messageWidth=width;
    }
   }
   if(hasInformative)
    informativeSize=[drawer sizeOfString:_informativeText withAttributes:informativeAttributes inSize:textSize];
   if(_showsSuppressionButton){
    NSFont *font=[[_suppressionButton cell] font]?:[NSFont systemFontOfSize:13];
    NSDictionary *attributes=[NSDictionary dictionaryWithObjectsAndKeys:font,NSFontAttributeName,nil];
    CGFloat titleRoom=TEXT_WIDTH-SUPPRESSION_TITLE_INSET;
    NSSize titleSize;

    [_suppressionButton sizeToFit];
    suppressionSize=[_suppressionButton frame].size;
    // a label wider than the column wraps onto more lines and the panel grows to hold them
    titleSize=[drawer sizeOfString:[_suppressionButton title] withAttributes:attributes inSize:NSMakeSize(titleRoom,NSStringDrawerLargeDimension)];
    if(suppressionSize.width>TEXT_WIDTH){
     suppressionSize.width=TEXT_WIDTH;
     suppressionSize.height=MAX(suppressionSize.height,ceil(titleSize.height)+2);
    }
   }

   // height of the stack, from the top edge down
   height=ICON_TOP+ICON_SIDE+ICON_MESSAGE_GAP;
   if(hasMessage)
    height+=messageSize.height;
   if(hasMessage && hasInformative)
    height+=INTERTEXT_GAP;
   height+=informativeSize.height;
   if(_accessoryView!=nil)
    height+=ACCESSORY_GAP+accessorySize.height;
   if(_showsSuppressionButton)
    height+=ACCESSORY_GAP+suppressionSize.height;
   height+=TEXT_BUTTON_GAP;
   for(i=0;i<count;i++){
    height+=BUTTON_HEIGHT;
    if(i<count-1)
     height+=(order[i+1]==cancel && count>2)?CANCEL_GAP:BUTTON_GAP;
   }
   height+=BOTTOM_MARGIN;

   // an accessory wider than the column widens the panel, as on macOS, instead of hanging past its edges
   float  panelWidth=MAX(PANEL_WIDTH,accessorySize.width+SIDE_MARGIN*2);

   NSView *content=[_window contentView];
   // a theme may give each alert style its own icon
   NSString *styleIcon=(_style==NSCriticalAlertStyle)?@"alertStop":((_style==NSInformationalAlertStyle)?@"alertNote":@"alertCaution");
   NSImage *themedIcon=(_icon==nil)?PDThemeIcon(styleIcon):nil;
   NSImage *icon=(_icon!=nil)?_icon:(themedIcon?:[self _applicationIcon]);

   y=ICON_TOP;
   if(icon!=nil){
    NSImageView *imageView=[[[NSImageView alloc] initWithFrame:NSMakeRect((panelWidth-ICON_SIDE)/2.,height-y-ICON_SIDE,ICON_SIDE,ICON_SIDE)] autorelease];

    [imageView setImage:icon];
    [content addSubview:imageView];

    // a critical alert wears the caution badge over the lower right of the application icon
    if(_icon==nil && themedIcon==nil && _style==NSCriticalAlertStyle && PDCautionBadge()!=nil){
     NSImageView *badge=[[[NSImageView alloc] initWithFrame:NSMakeRect((panelWidth-ICON_SIDE)/2.+ICON_SIDE/2.,height-y-ICON_SIDE,ICON_SIDE/2.,ICON_SIDE/2.)] autorelease];

     [badge setImage:PDCautionBadge()];
     [content addSubview:badge];
    }
   }
   y+=ICON_SIDE+ICON_MESSAGE_GAP;

   if(hasMessage){
    NSRect frame=NSMakeRect((panelWidth-messageWidth)/2.-TEXTFIELD_MARGIN,height-y-messageSize.height-TEXTFIELD_MARGIN,messageWidth+TEXTFIELD_MARGIN*2,messageSize.height+TEXTFIELD_MARGIN*2);
    NSTextField *textField=[[[NSTextField alloc] initWithFrame:frame] autorelease];

    [textField setAttributedStringValue:[[[NSAttributedString alloc] initWithString:_messageText attributes:messageAttributes] autorelease]];
    [textField setAlignment:NSCenterTextAlignment];
    [textField setEditable:NO];
    [textField setSelectable:YES];
    [textField setBordered:NO];
    [textField setDrawsBackground:NO];
    [content addSubview:textField];
    y+=messageSize.height;
    if(hasInformative)
     y+=INTERTEXT_GAP;
   }

   if(hasInformative){
    NSRect frame=NSMakeRect((panelWidth-TEXT_WIDTH)/2.-TEXTFIELD_MARGIN,height-y-informativeSize.height-TEXTFIELD_MARGIN,TEXT_WIDTH+TEXTFIELD_MARGIN*2,informativeSize.height+TEXTFIELD_MARGIN*2);
    NSTextField *textField=[[[NSTextField alloc] initWithFrame:frame] autorelease];

    [textField setAttributedStringValue:[[[NSAttributedString alloc] initWithString:_informativeText attributes:informativeAttributes] autorelease]];
    [textField setAlignment:NSCenterTextAlignment];
    [textField setEditable:NO];
    [textField setSelectable:YES];
    [textField setBordered:NO];
    [textField setDrawsBackground:NO];
    [content addSubview:textField];
    y+=informativeSize.height;
   }

   if(_accessoryView!=nil){
    NSRect frame=[_accessoryView frame];

    y+=ACCESSORY_GAP;
    frame.origin.x=floor((panelWidth-frame.size.width)/2.);
    frame.origin.y=height-y-frame.size.height;
    [_accessoryView setFrame:frame];
    [content addSubview:_accessoryView];
    y+=frame.size.height;
   }

   if(_showsSuppressionButton){
    NSRect frame=NSMakeRect((panelWidth-TEXT_WIDTH)/2.,0,MIN(suppressionSize.width,TEXT_WIDTH),suppressionSize.height);

    y+=ACCESSORY_GAP;
    frame.origin.y=height-y-frame.size.height;
    [_suppressionButton setFrame:frame];
    [content addSubview:_suppressionButton];
    y+=frame.size.height;
   }

   y+=TEXT_BUTTON_GAP;
   for(i=0;i<count;i++){
    NSButton *button=[order objectAtIndex:i];

    [button setFrame:NSMakeRect(SIDE_MARGIN,height-y-BUTTON_HEIGHT,panelWidth-SIDE_MARGIN*2,BUTTON_HEIGHT)];
    [content addSubview:button];
    y+=BUTTON_HEIGHT;
    if(i<count-1)
     y+=(order[i+1]==cancel && count>2)?CANCEL_GAP:BUTTON_GAP;
   }

   NSRect contentRect={{0,0},{panelWidth,height}};
   NSRect frame=[[_window class] frameRectForContentRect:contentRect styleMask:[_window styleMask]];

   // This stops the platform window from trying to impose a different size on us
   // Which for some reason it wants to do.
   [_window setMinSize: frame.size];
   [_window setMaxSize: frame.size];

   [_window setFrame:frame display:NO];
   _needsLayout=NO;
}

-(void)layoutIfNeeded {
// This isn't an optimization per se, it is to prevent relayout after a manual layout
   if(_needsLayout){
    if([_buttons count]==0){
     [self addButtonWithTitle:NSLocalizedStringFromTableInBundle(@"OK", nil, [NSBundle bundleForClass: [NSAlert class]], @"Default button title for NSAlert")];
    }

    [self layout];
   }
}

/* The block form of the same sheet: it shares sheetDidEnd:, so whichever of
 * the two was used gets its callback. */
-(void)beginSheetModalForWindow:(NSWindow *)window completionHandler:(void (^)(NSInteger returnCode))handler {
   [_sheetCompletionHandler release];
   _sheetCompletionHandler=[handler copy];

   [self beginSheetModalForWindow:window modalDelegate:nil didEndSelector:NULL contextInfo:NULL];
}

-(void)sheetDidEnd:(NSWindow *)sheet returnCode:(NSInteger)returnCode contextInfo:(void *)contextInfo {
   typedef void (*alertDidEnd)(id,SEL,NSAlert *,NSInteger,void *);

   if (_sheetCompletionHandler!=nil) {
    void (^handler)(NSInteger)=_sheetCompletionHandler;

    _sheetCompletionHandler=nil;
    handler(returnCode);
    [handler release];
   }

   if (_sheetDidEnd) {
    alertDidEnd endFunction=(alertDidEnd)[_sheetDelegate methodForSelector:_sheetDidEnd];

    endFunction(_sheetDelegate,_sheetDidEnd,self,returnCode,contextInfo);
   }
   [self release];
}

-(void)beginSheetModalForWindow:(NSWindow *)window modalDelegate:delegate didEndSelector:(SEL)selector contextInfo:(void *)info {
   [_window setStyleMask:NSDocModalWindowMask];
   [self layoutIfNeeded];
   [_window setDefaultButtonCell:[[_buttons objectAtIndex:0] cell]];
   _sheetDelegate=delegate;
   _sheetDidEnd=selector;

   [self retain];
   [NSApp beginSheet:_window modalForWindow:window modalDelegate:self didEndSelector:@selector(sheetDidEnd:returnCode:contextInfo:) contextInfo:info];
}

-(NSInteger)runModal {
   [_window setLevel: NSModalPanelWindowLevel];
   [_window setStyleMask:NSTitledWindowMask|NSFullSizeContentViewWindowMask];
   [self layoutIfNeeded];
   [_window setDefaultButtonCell:[[_buttons objectAtIndex:0] cell]];
   return [NSApp runModalForWindow:_window];
}

-(void)_alertButton:sender {
   if([_window isSheet])
    [NSApp endSheet:_window returnCode:[sender tag]];
   else
    [NSApp stopModalWithCode:[sender tag]];

    [_window close];
   }

@end
