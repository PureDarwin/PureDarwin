// SecurityAgent - the password dialog pdauthd shows when a process asks for an administrator's rights
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Usage (pdauthd only): SecurityAgent <attempt> <program> <right>...
// pdauthd starts it as its own user (_securityagent), in a new session, on a display pdauthd connected (fd 4,
// WAYLAND_SOCKET), with fd 3 a pipe back to pdauthd. It shows the
// requesting program (pdauthd took the path from the kernel's audit token) and every right that will be
// granted, then writes the name, a NUL, the password and a NUL to fd 3 and exits 0. Cancel, or no screen to
// show it on, exits 1 with nothing written. The requesting app never sees the answer: it is not this
// process's parent and holds no end of the pipe. pdauthd checks the password and the admin group.
//
// pdauthd also names the requesting user, from the uid in the request's audit token, and that user's look:
// PDAUTH_USER (short name, filled into the name field), PDAUTH_REALNAME, PDAUTH_DARK, PDAUTH_ACCENT and
// PDAUTH_BACKDROP (a descriptor with the user's desktop in small, as plain pixels) or without that PDAUTH_PICTURE
// (one of the system's desktop pictures by name). The dialog is drawn the way loginwindow draws
// the login screen (LoginStyle.m): the frosted picture, the round face, pill-shaped fields and glass buttons.

#import <AppKit/AppKit.h>
#import "LoginStyle.h"
#import "PDBackdrop.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <unistd.h>

#define PANEL_WIDTH 380.
#define FIELD_WIDTH 260.
#define FIELD_HEIGHT 32.
#define BUTTON_WIDTH 124.
#define BUTTON_HEIGHT 30.
#define FACE_SIDE 64.
// room around the panel for its shadow, the window itself has none: the compositor would shade its square corners
#define MARGIN 28.
// pdauthd takes a name under 256 bytes and a password under 512, both with their NUL
#define NAME_MAX_BYTES 255
#define PASSWORD_MAX_BYTES 511

enum { FieldName, FieldPassword };
enum { HitNone, HitName, HitPassword, HitSubmit, HitOK, HitCancel };

// a borderless window never becomes key on its own, the dialog has to take the keyboard
@interface AgentWindow : NSWindow
@end

@implementation AgentWindow
- (BOOL)canBecomeKeyWindow
{
    return YES;
}

- (BOOL)canBecomeMainWindow
{
    return YES;
}
@end

@interface AgentView : NSView {
@public
    NSString *_title, *_user, *_realName, *_hint;
    NSArray *_info;
    NSMutableString *_name, *_password;
    int _focus, _pressed;
    BOOL _dark, _caret;
    NSColor *_accent;
    NSImage *_wall;
    CGFloat _shake;
    NSDate *_shakeStart;
    NSTimer *_shakeTimer, *_blink;
    NSRect _panel, _faceRect, _nameRect, _passwordRect, _submitRect, _okRect, _cancelRect;
    CGFloat _titleTop, _infoTop, _hintTop;
}
- (void)layoutFor:(NSScreen *)screen;
- (void)shake;
@end

static NSDictionary *titleAttrs(void)
{
    return @{ NSFontAttributeName: LWFont(@"Inter-SemiBold", 15), NSForegroundColorAttributeName: LWWhite(1),
              NSShadowAttributeName: LWTextShadow(3, .25) };
}

static NSDictionary *infoAttrs(BOOL strong)
{
    return @{ NSFontAttributeName: LWFont(@"Inter-Regular", 11), NSForegroundColorAttributeName: LWWhite(strong ? .95 : .78),
              NSShadowAttributeName: LWTextShadow(2, .25) };
}

static NSDictionary *hintAttrs(void)
{
    return @{ NSFontAttributeName: LWFont(@"Inter-Regular", 12), NSForegroundColorAttributeName: LWRGBA(0xff, 0xd0, 0xcc, 1),
              NSShadowAttributeName: LWTextShadow(2, .25) };
}

// lines no wider than width: words where they fit, a word too long for a line (a path) by characters
static void wrapInto(NSMutableArray *lines, NSString *text, NSDictionary *attrs, CGFloat width, BOOL strong)
{
    NSMutableString *line = [NSMutableString string];

    for (NSString *word in [text componentsSeparatedByString:@" "]) {
        NSString *candidate = [line length] ? [NSString stringWithFormat:@"%@ %@", line, word] : word;

        if ([candidate sizeWithAttributes:attrs].width <= width) {
            [line setString:candidate];
            continue;
        }
        if ([line length]) {
            [lines addObject:@[ [[line copy] autorelease], @(strong) ]];
            [line setString:@""];
        }
        for (NSUInteger i = 0; i < [word length]; i++) {
            NSString *more = [line stringByAppendingString:[word substringWithRange:NSMakeRange(i, 1)]];

            if ([line length] && [more sizeWithAttributes:attrs].width > width) {
                [lines addObject:@[ [[line copy] autorelease], @(strong) ]];
                [line setString:[word substringWithRange:NSMakeRange(i, 1)]];
            } else {
                [line setString:more];
            }
        }
    }
    if ([line length])
        [lines addObject:@[ [[line copy] autorelease], @(strong) ]];
}

// a repeating timer that also fires while the dialog runs modal
static NSTimer *modalTimer(NSTimeInterval interval, id target, SEL action, BOOL repeats)
{
    NSTimer *t = [NSTimer timerWithTimeInterval:interval target:target selector:action userInfo:nil repeats:repeats];

    [[NSRunLoop currentRunLoop] addTimer:t forMode:NSDefaultRunLoopMode];
    [[NSRunLoop currentRunLoop] addTimer:t forMode:NSModalPanelRunLoopMode];
    return t;
}

static BOOL utf8Fits(NSString *s, NSUInteger max)
{
    return [s lengthOfBytesUsingEncoding:NSUTF8StringEncoding] <= max;
}

@implementation AgentView

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)isOpaque
{
    return NO;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

// the stack from the top: face, title, the explanation, the hint, the two fields, the buttons
- (void)layoutFor:(NSScreen *)screen
{
    CGFloat y = 24, cx = PANEL_WIDTH / 2;

    _faceRect = NSMakeRect(cx - FACE_SIDE / 2, y, FACE_SIDE, FACE_SIDE);
    y += FACE_SIDE + 14;
    _titleTop = y;
    y += ceil([_title sizeWithAttributes:titleAttrs()].height) + 8;
    _infoTop = y;
    y += [_info count] * 15;
    _hintTop = y + 10;
    y += _hint != nil ? 10 + 16 + 14 : 16;
    _nameRect = NSMakeRect(cx - FIELD_WIDTH / 2, y, FIELD_WIDTH, FIELD_HEIGHT);
    y += FIELD_HEIGHT + 10;
    _passwordRect = NSMakeRect(cx - FIELD_WIDTH / 2, y, FIELD_WIDTH, FIELD_HEIGHT);
    _submitRect = NSMakeRect(NSMaxX(_passwordRect) - 4 - 24, NSMinY(_passwordRect) + 4, 24, 24);
    y += FIELD_HEIGHT + 20;
    _cancelRect = NSMakeRect(cx - 6 - BUTTON_WIDTH, y, BUTTON_WIDTH, BUTTON_HEIGHT);
    _okRect = NSMakeRect(cx + 6, y, BUTTON_WIDTH, BUTTON_HEIGHT);
    y += BUTTON_HEIGHT + 22;
    _panel = NSMakeRect(0, 0, PANEL_WIDTH, y);
    [self setFrame:NSInsetRect(_panel, -MARGIN, -MARGIN)];
    [_wall release];
    _wall = nil;
    (void)screen;
}

// the Dock's small copy of the desktop, nil when there is none or it is short
static NSImage *backdrop(void)
{
    const char *number = getenv("PDAUTH_BACKDROP");
    uint8_t bytes[PD_BACKDROP_BYTES];
    int fd = number != NULL ? atoi(number) : -1;
    ssize_t got = fd > 4 ? pread(fd, bytes, sizeof(bytes), 0) : -1;

    if (fd > 4)
        close(fd);
    if (got != (ssize_t)sizeof(bytes))
        return nil;
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:PD_BACKDROP_WIDTH
        pixelsHigh:PD_BACKDROP_HEIGHT bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
        colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:PD_BACKDROP_WIDTH * 4 bitsPerPixel:32] autorelease];
    for (int y = 0, i = 0; y < PD_BACKDROP_HEIGHT; y++) {
        uint8_t *out = [rep bitmapData] + y * [rep bytesPerRow];
        for (int x = 0; x < PD_BACKDROP_WIDTH; x++, i += 3, out += 4)
            memcpy(out, bytes + i, 3), out[3] = 255;
    }
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(PD_BACKDROP_WIDTH, PD_BACKDROP_HEIGHT)] autorelease];
    [image addRepresentation:rep];
    return image;
}

- (void)loadPicture:(NSString *)name
{
    NSString *path = [[@"/System/Library/Desktop Pictures" stringByAppendingPathComponent:name ?: @"Sunset"]
                      stringByAppendingPathExtension:@"jpg"];
    NSImage *picture = backdrop() ?: [[[NSImage alloc] initWithContentsOfFile:path] autorelease];

    if (picture == nil && name != nil)
        picture = [[[NSImage alloc] initWithContentsOfFile:@"/System/Library/Desktop Pictures/Sunset.jpg"] autorelease];
    NSImage *frosted = LWFrosted(picture, (int)NSWidth(_panel) / 2, (int)NSHeight(_panel) / 2);
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(_panel, .5, .5) xRadius:18 yRadius:18];

    // the panel composed once: its rounded shape, the picture inside it only, loginwindow's tint over that and
    // a little more so the text reads (a path clip is not enough here, it would keep the square corners)
    _wall = [[NSImage alloc] initWithSize:_panel.size];
    [_wall lockFocus];
    [[NSColor clearColor] set];
    NSRectFillUsingOperation(_panel, NSCompositeCopy);
    [LWRGBA(0xd9, 0x77, 0x5a, 1) setFill];
    [shape fill];
    if (frosted != nil) {
        [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
        [frosted drawInRect:NSInsetRect(_panel, -20, -20) fromRect:NSZeroRect operation:NSCompositeSourceAtop fraction:1];
    }
    [(_dark ? LWRGBA(10, 6, 8, .55) : LWRGBA(40, 18, 12, .28)) setFill];
    NSRectFillUsingOperation(_panel, NSCompositeSourceAtop);
    [_wall unlockFocus];
}

- (NSString *)faceName
{
    // the full name while the field still holds the requester's own short name, else what was typed
    if (_realName != nil && [_name isEqualToString:_user ?: @""])
        return _realName;
    return [_name length] ? _name : @"?";
}

- (void)drawButton:(NSRect)r title:(NSString *)title primary:(BOOL)primary pressed:(BOOL)pressed
{
    NSBezierPath *pill = [NSBezierPath bezierPathWithRoundedRect:r xRadius:NSHeight(r) / 2 yRadius:NSHeight(r) / 2];
    NSDictionary *attrs = @{ NSFontAttributeName: LWFont(@"Inter-Medium", 13), NSForegroundColorAttributeName: LWWhite(1),
                             NSShadowAttributeName: LWTextShadow(2, .2) };
    NSSize ts = [title sizeWithAttributes:attrs];

    if (primary) {
        [[_accent colorWithAlphaComponent:pressed ? .7 : .9] setFill];
        [pill fill];
        [LWWhite(.3) setStroke];
        [pill setLineWidth:.5];
        [pill stroke];
    } else {
        LWGlass(pill, _dark);
        if (pressed) {
            [LWWhite(.15) setFill];
            [pill fill];
        }
    }
    [title drawAtPoint:NSMakePoint(floor(NSMidX(r) - ts.width / 2), floor(NSMidY(r) - ts.height / 2)) withAttributes:attrs];
}

// the arrow in the password field, as on the login screen, once there is something to send
- (void)drawSubmit
{
    NSRect r = _submitRect;
    NSBezierPath *circle = [NSBezierPath bezierPathWithOvalInRect:r];
    NSBezierPath *arrow = [NSBezierPath bezierPath];
    CGFloat cx = NSMidX(r), cy = NSMidY(r);

    if ([_password length] == 0)
        return;
    [LWWhite(_pressed == HitSubmit ? .4 : .28) setFill];
    [circle fill];
    [arrow moveToPoint:NSMakePoint(cx - 5, cy)];
    [arrow lineToPoint:NSMakePoint(cx + 5, cy)];
    [arrow moveToPoint:NSMakePoint(cx + 1, cy - 4)];
    [arrow lineToPoint:NSMakePoint(cx + 5, cy)];
    [arrow lineToPoint:NSMakePoint(cx + 1, cy + 4)];
    [arrow setLineWidth:1.8];
    [arrow setLineCapStyle:NSRoundLineCapStyle];
    [arrow setLineJoinStyle:NSRoundLineJoinStyle];
    [LWWhite(1) setStroke];
    [arrow stroke];
}

// the caret after the text of the field that has the keyboard
- (void)drawCaretIn:(NSRect)field text:(NSString *)text secure:(BOOL)secure right:(CGFloat)right
{
    NSDictionary *attrs = @{ NSFontAttributeName: LWFont(@"Inter-Regular", 14), NSKernAttributeName: @(secure && [text length] ? 1.1 : 0) };
    NSString *shown = secure ? [@"" stringByPaddingToLength:[text length] withString:@"•" startingAtIndex:0] : text;
    CGFloat x = NSMinX(field) + 14 + ([shown length] ? [shown sizeWithAttributes:attrs].width : 0);

    if (!_caret)
        return;
    x = MIN(x, NSMaxX(field) - right);
    [LWWhite(.95) setFill];
    NSRectFill(NSMakeRect(floor(x) + 1, NSMidY(field) - 8, 1.5, 16));
}

- (void)drawRect:(NSRect)dirty
{
    CGFloat dx = floor(_shake);
    NSBezierPath *panel = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(_panel, .5, .5) xRadius:18 yRadius:18];

    [[NSColor clearColor] set];
    NSRectFillUsingOperation([self bounds], NSCompositeCopy);

    // everything below is in the panel's coordinates
    NSAffineTransform *shift = [NSAffineTransform transform];
    [shift translateXBy:MARGIN yBy:MARGIN];
    [shift concat];

    // the shadow loginwindow puts under the face, here under the whole panel
    NSShadow *shadow = [[[NSShadow alloc] init] autorelease];
    [shadow setShadowOffset:NSMakeSize(0, -8)];
    [shadow setShadowBlurRadius:24];
    [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.35]];
    [NSGraphicsContext saveGraphicsState];
    [shadow set];
    [LWRGBA(0x60, 0x40, 0x38, 1) setFill];
    [panel fill];
    [NSGraphicsContext restoreGraphicsState];

    // the panel: the frosted desktop picture under loginwindow's tint
    if (_wall == nil)
        [self loadPicture:nil];
    [_wall drawInRect:_panel fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
    [LWWhite(_dark ? .18 : .35) setStroke];
    [panel setLineWidth:1];
    [panel stroke];

    LWDrawFace(NSOffsetRect(_faceRect, dx, 0), nil, [self faceName], 1);

    NSDictionary *ta = titleAttrs();
    NSSize ts = [_title sizeWithAttributes:ta];
    [_title drawAtPoint:NSMakePoint(floor(NSMidX(_panel) - ts.width / 2), _titleTop) withAttributes:ta];

    CGFloat y = _infoTop;
    for (NSArray *line in _info) {
        NSDictionary *ia = infoAttrs([line[1] boolValue]);
        NSSize ls = [line[0] sizeWithAttributes:ia];

        [line[0] drawAtPoint:NSMakePoint(floor(NSMidX(_panel) - ls.width / 2), y) withAttributes:ia];
        y += 15;
    }
    if (_hint != nil) {
        NSDictionary *ha = hintAttrs();
        NSSize hs = [_hint sizeWithAttributes:ha];

        [_hint drawAtPoint:NSMakePoint(floor(NSMidX(_panel) - hs.width / 2 + dx), _hintTop) withAttributes:ha];
    }

    NSRect nameRect = NSOffsetRect(_nameRect, dx, 0), passwordRect = NSOffsetRect(_passwordRect, dx, 0);
    LWDrawField(nameRect, _name, NSLocalizedString(@"Name", @""), NO, _focus == FieldName ? _accent : nil, _dark, 1, 14);
    LWDrawField(passwordRect, _password, NSLocalizedString(@"Password", @""), YES, _focus == FieldPassword ? _accent : nil,
                _dark, 1, 32);
    if (_focus == FieldName)
        [self drawCaretIn:nameRect text:_name secure:NO right:14];
    else
        [self drawCaretIn:passwordRect text:_password secure:YES right:32];
    if (dx == 0)
        [self drawSubmit];

    [self drawButton:_cancelRect title:NSLocalizedString(@"Cancel", @"") primary:NO pressed:_pressed == HitCancel];
    [self drawButton:_okRect title:NSLocalizedString(@"OK", @"") primary:YES pressed:_pressed == HitOK];
}

- (void)blink:(NSTimer *)timer
{
    _caret = !_caret;
    [self setNeedsDisplay:YES];
}

- (void)restartBlink
{
    _caret = YES;
    [_blink invalidate];
    _blink = modalTimer(.55, self, @selector(blink:), YES);
    [self setNeedsDisplay:YES];
}

- (void)focus:(int)field
{
    _focus = field;
    [self restartBlink];
}

- (void)shakeStep:(NSTimer *)timer
{
    NSTimeInterval t = -[_shakeStart timeIntervalSinceNow];

    _shake = LWShakeOffset(t);
    if (t >= LW_SHAKE_SECONDS) {
        _shake = 0;
        [_shakeTimer invalidate];
        _shakeTimer = nil;
    }
    [self setNeedsDisplay:YES];
}

- (void)shake
{
    [_shakeStart release];
    _shakeStart = [[NSDate date] retain];
    if (_shakeTimer == nil)
        _shakeTimer = modalTimer(1.0 / 60, self, @selector(shakeStep:), YES);
}

- (void)finish:(NSInteger)code
{
    [_blink invalidate];
    _blink = nil;
    [NSApp stopModalWithCode:code];
}

// OK needs a name and a password: the first empty one gets the keyboard instead
- (void)submit
{
    if ([_name length] == 0) {
        [self focus:FieldName];
        return;
    }
    if ([_password length] == 0) {
        [self focus:FieldPassword];
        return;
    }
    [self finish:NSAlertFirstButtonReturn];
}

- (NSPoint)panelPoint:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    return NSMakePoint(p.x - MARGIN, p.y - MARGIN);
}

- (int)hitAt:(NSPoint)p
{
    if ([_password length] && NSPointInRect(p, NSInsetRect(_submitRect, -4, -4)))
        return HitSubmit;
    if (NSPointInRect(p, _nameRect))
        return HitName;
    if (NSPointInRect(p, _passwordRect))
        return HitPassword;
    if (NSPointInRect(p, _okRect))
        return HitOK;
    if (NSPointInRect(p, _cancelRect))
        return HitCancel;
    return HitNone;
}

- (void)mouseDown:(NSEvent *)event
{
    int hit = [self hitAt:[self panelPoint:event]];

    [[self window] makeFirstResponder:self];
    if (hit == HitName)
        [self focus:FieldName];
    else if (hit == HitPassword)
        [self focus:FieldPassword];
    else if (hit == HitSubmit || hit == HitOK || hit == HitCancel)
        _pressed = hit;
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)event
{
    // a pressed button lets go while the pointer is off it, as a button does
    if (_pressed != HitNone)
        [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    int pressed = _pressed, hit = [self hitAt:[self panelPoint:event]];

    _pressed = HitNone;
    [self setNeedsDisplay:YES];
    if (pressed == HitNone || hit != pressed)
        return;
    if (pressed == HitCancel)
        [self finish:NSAlertSecondButtonReturn];
    else
        [self submit];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event characters];
    unichar c = [chars length] ? [chars characterAtIndex:0] : 0;
    NSUInteger mods = [event modifierFlags];
    NSMutableString *text = _focus == FieldName ? _name : _password;

    if ((mods & NSCommandKeyMask) != 0) {
        if (c == '.')
            [self finish:NSAlertSecondButtonReturn];
        return;
    }
    if (c == 27) {
        [self finish:NSAlertSecondButtonReturn];
        return;
    }
    if (c == '\r' || c == 3) {
        [self submit];
        return;
    }
    if (c == '\t' || c == 25 || c == NSDownArrowFunctionKey || c == NSUpArrowFunctionKey) {
        [self focus:_focus == FieldName ? FieldPassword : FieldName];
        return;
    }
    if (c == 127 || c == 8) {
        NSUInteger n = [text length];

        // a character outside the basic plane is two units, both go
        if (n >= 2 && CFStringIsSurrogateLowCharacter([text characterAtIndex:n - 1]) &&
            CFStringIsSurrogateHighCharacter([text characterAtIndex:n - 2]))
            [text deleteCharactersInRange:NSMakeRange(n - 2, 2)];
        else if (n > 0)
            [text deleteCharactersInRange:NSMakeRange(n - 1, 1)];
    } else if (c >= 0x20 && c < 0xf700 && c != 0x7f) {
        NSString *more = [text stringByAppendingString:chars];

        if (!utf8Fits(more, _focus == FieldName ? NAME_MAX_BYTES : PASSWORD_MAX_BYTES))
            return;
        [text appendString:chars];
    } else {
        return;
    }
    [self restartBlink];
}

@end

static int
writeAll(const char *s, size_t len)
{
    while (len > 0) {
        ssize_t n = write(3, s, len);
        if (n <= 0)
            return -1;
        s += n;
        len -= (size_t)n;
    }
    return 0;
}

// an environment entry from pdauthd, as text, nil when absent or not UTF-8
static NSString *fromPdauthd(const char *key)
{
    const char *v = getenv(key);

    return v != NULL && v[0] ? [NSString stringWithUTF8String:v] : nil;
}

int
main(int argc, char *argv[])
{
    // no debugger may attach to read the password out of this process
    ptrace(PT_DENY_ATTACH, 0, 0, 0);
    if (argc < 4)
        return 1;
    @autoreleasepool {
        int attempt = atoi(argv[1]);
        NSString *program = [NSString stringWithUTF8String:argv[2]] ?: [NSString stringWithCString:argv[2] encoding:NSISOLatin1StringEncoding];

        [NSApplication sharedApplication];
        if (NSApp == nil || program == nil)
            return 1;

        AgentView *view = [[AgentView alloc] initWithFrame:NSMakeRect(0, 0, PANEL_WIDTH, 100)];
        // the title never comes from the program: a program can be named anything (see the Finder exception below)
        // only the system's own Finder, at the one path only root can put a program, is named in the title
        // and Settings, at the path under /Applications only root can change, and Installer beside Finder
        BOOL finder = [program isEqualToString:@"/System/Library/CoreServices/Finder.app/Contents/MacOS/Finder"];
        BOOL settings = [program isEqualToString:@"/Applications/Settings.app/Contents/MacOS/Settings"];
        BOOL installer = [program isEqualToString:@"/System/Library/CoreServices/Installer.app/Contents/MacOS/Installer"];
        view->_title = [(finder ? @"Finder wants to make changes." :
            installer ? @"Installer wants to install new software." :
            settings ? @"Settings wants to change a system-wide setting." : @"Administrator authorization") retain];

        NSMutableArray *info = [NSMutableArray array];
        CGFloat width = PANEL_WIDTH - 56;
        wrapInto(info, @"A program asks for an administrator's name and password to make changes.", infoAttrs(NO), width, NO);
        [info addObject:@[ @"", @NO ]];
        wrapInto(info, @"Program (full path):", infoAttrs(NO), width, NO);
        wrapInto(info, program, infoAttrs(YES), width, YES);
        [info addObject:@[ @"", @NO ]];
        wrapInto(info, @"Rights:", infoAttrs(NO), width, NO);
        for (int i = 3; i < argc; i++)
            wrapInto(info, [NSString stringWithUTF8String:argv[i]] ?: @"?", infoAttrs(YES), width, YES);
        view->_info = [info retain];
        if (attempt > 0)
            view->_hint = [@"The name or password was not right." retain];

        // the requester's own name, so most people only type their password; it stays editable, an administrator
        // may be someone else
        view->_user = [fromPdauthd("PDAUTH_USER") retain];
        view->_realName = [fromPdauthd("PDAUTH_REALNAME") retain];
        view->_name = [[NSMutableString alloc] initWithString:view->_user ?: @""];
        view->_password = [[NSMutableString alloc] init];
        view->_dark = getenv("PDAUTH_DARK") != NULL && strcmp(getenv("PDAUTH_DARK"), "1") == 0;
        view->_accent = [LWAccentColor(getenv("PDAUTH_ACCENT") ? @(atoi(getenv("PDAUTH_ACCENT"))) : nil) retain];
        view->_focus = [view->_name length] ? FieldPassword : FieldName;
        view->_pressed = HitNone;

        NSScreen *screen = [NSScreen mainScreen] ?: [[NSScreen screens] firstObject];
        [view layoutFor:screen];
        [view loadPicture:fromPdauthd("PDAUTH_PICTURE")];

        NSRect frame = [view frame], area = screen ? [screen frame] : NSMakeRect(0, 0, 1024, 768);
        frame.origin = NSMakePoint(floor(NSMidX(area) - NSWidth(frame) / 2), floor(NSMidY(area) - NSHeight(frame) / 2 + NSHeight(area) / 10));
        AgentWindow *window = [[AgentWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask
                                                               backing:NSBackingStoreBuffered defer:NO];
        [window setOpaque:NO];
        [window setBackgroundColor:[NSColor clearColor]];
        [window setHasShadow:NO];
        // the screen saver's level: above every window, and the compositor gives it the keyboard alone, so no
        // other program sees the password typed (a popup menu's level would get no keyboard at all)
        [window setLevel:NSScreenSaverWindowLevel];
        [window setContentView:view];
        [window setInitialFirstResponder:view];
        [NSApp activateIgnoringOtherApps:YES];
        [window makeKeyAndOrderFront:nil];
        [window makeFirstResponder:view];
        [view restartBlink];
        // a wrong answer shakes the dialog, as the login screen does, once it is on screen
        if (attempt > 0)
            modalTimer(.35, view, @selector(shake), NO);

        NSInteger answer = [NSApp runModalForWindow:window];
        [window orderOut:nil];
        if (answer != NSAlertFirstButtonReturn)
            return 1;

        const char *u = [view->_name UTF8String], *p = [view->_password UTF8String];
        if (u == NULL || p == NULL || u[0] == '\0')
            return 1;
        if (writeAll(u, strlen(u) + 1) != 0 || writeAll(p, strlen(p) + 1) != 0)
            return 1;
        [view->_password setString:@""];
        close(3);
        return 0;
    }
}
