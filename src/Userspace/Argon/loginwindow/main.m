// main.m - loginwindow: the login screen, then the person's session as that person
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// runs as root on the system compositor and starts the session through gui-session, which becomes the user

#import <AppKit/AppKit.h>
#import "LoginStyle.h"
#import "BrightnessKeeper.h"
#import "PowerAsk.h"
#include "pdaccounts.h"
#include "fp_client.h"
#include <SystemConfiguration/SCDynamicStoreSetSpecificPrivate.h>
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <sys/ucontext.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <math.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOGIN_PREFS @"/Library/Preferences/org.puredarwin.loginwindow.plist"
#define USER_SESSION "/usr/libexec/pd-user-session"
// makes the person's gui domain, loads their LaunchAgents and runs the session in it as them, as macOS does at login
#define GUI_SESSION "/usr/libexec/gui-session"
// macOS's own key for the account that logs in at startup
#define AUTOLOGIN_PREFS @"/Library/Preferences/com.apple.loginwindow.plist"
// once a boot, launchd empties /var/run
#define AUTOLOGIN_DONE "/var/run/org.puredarwin.loginwindow.autologin"
// macOS's mark that the first boot's setup is finished
#define SETUP_DONE "/var/db/.AppleSetupDone"
// the running session: who, its setsid and its mark
#define SESSION_FILE "/var/run/org.puredarwin.loginwindow.session"
#define SESSION_KEY "PD_LOGIN_SESSION="
uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_get_state(int token, uint64_t *state64);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_post(const char *name);

extern char **environ;

// the person's choice as the compositor has it, this process cannot read their preferences
static int accessibilityToken(void)
{
    static int token = -1;

    if (token == -1 && notify_register_check("org.puredarwin.WindowServer.accessibility", &token) != 0)
        token = -1;
    return token;
}

static BOOL motionReduced(void)
{
    uint64_t state = 0;

    return accessibilityToken() != -1 && notify_get_state(accessibilityToken(), &state) == 0 && (state & 0x2) != 0;
}

// the next person types a password without the last one's sticky and slow keys, the menu bar brings their own back
static void typeAsUsual(void)
{
    uint64_t state = 0;

    if (accessibilityToken() == -1 || notify_get_state(accessibilityToken(), &state) != 0 || (state & 0x30) == 0)
        return;
    notify_set_state(accessibilityToken(), state & ~0x30ull);
    notify_post("org.puredarwin.WindowServer.accessibility");
}

// one account as the screen needs it
@interface Person : NSObject {
@public
    NSString *account, *realName, *home, *picture, *shell;
    uid_t uid;
    gid_t gid;
}
@end

@implementation Person
- (void)dealloc
{
    [account release];
    [realName release];
    [home release];
    [picture release];
    [shell release];
    [super dealloc];
}
@end

static NSString *attr(CFDictionaryRef rec, const char *key)
{
    char buf[1024];

    return pda_attr(rec, key, buf, sizeof(buf)) ? [NSString stringWithUTF8String:buf] : nil;
}

static NSArray *loadPeople(void)
{
    CFArrayRef names = pda_copy_user_names();
    NSMutableArray *people = [NSMutableArray array];

    for (CFIndex i = 0; i < CFArrayGetCount(names); i++) {
        char name[256];
        CFMutableDictionaryRef rec;
        Person *p;

        if (!CFStringGetCString(CFArrayGetValueAtIndex(names, i), name, sizeof(name), kCFStringEncodingUTF8))
            continue;
        rec = pda_copy_user(name);
        if (rec == NULL)
            continue;
        // a service account an installer made, such as one with /usr/bin/false for a shell, is nobody to log in
        if (!pda_is_person(rec)) {
            CFRelease(rec);
            continue;
        }
        p = [[[Person alloc] init] autorelease];
        p->account = [[NSString alloc] initWithUTF8String:name];
        p->realName = [attr(rec, "realname") ?: p->account copy];
        p->home = [attr(rec, "home") ?: [@"/Users" stringByAppendingPathComponent:p->account] copy];
        p->picture = [attr(rec, "picture") copy];
        p->shell = [attr(rec, "shell") ?: @"/bin/zsh" copy];
        p->uid = (uid_t)[attr(rec, "uid") intValue];
        p->gid = attr(rec, "gid") ? (gid_t)[attr(rec, "gid") intValue] : PDA_STAFF_GID;
        CFRelease(rec);
        if (p->uid >= PDA_FIRST_UID)
            [people addObject:p];
    }
    CFRelease(names);
    return people;
}

// a person's own preference file, read straight from their home since loginwindow runs before them
static id personPref(Person *p, NSString *domain, NSString *key)
{
    NSString *path = [NSString stringWithFormat:@"%@/Library/Preferences/%@.plist", p ? p->home : @"/var/root", domain];
    NSDictionary *prefs = [NSDictionary dictionaryWithContentsOfFile:path];

    return prefs[key];
}

typedef enum { HitNone, HitSubmit, HitSleep, HitRestart, HitShutDown, HitPrev, HitNext, HitField } Hit;

@interface LoginView : NSView {
@public
    NSArray *_people;
    NSUInteger _current;
    NSMutableString *_password;
    NSString *_hint;
    BOOL _hintBad, _busy, _dark;
    NSInteger _tries;
    NSDate *_lockedUntil;
    NSImage *_wall;
    NSColor *_accent;
    BOOL _clock24;
    CGFloat _shake, _fade, _spin;
    NSTimer *_animation, *_tick;
    NSDate *_shakeStart, *_fadeStart;
    NSRect _submitRect, _fieldRect, _prevRect, _nextRect, _powerRects[3];
    id _target;
    SEL _action;
    NSString *_placeholder;
    // the wall at the view's size with its tint, so a partial redraw copies it instead of scaling
    NSImage *_wallFull;
    NSImage *_photo;
    NSString *_photoPath, *_hostText;
}
- (void)loadLook;
- (void)drawWallInRect:(NSRect)b;
- (Person *)person;
- (void)reset;
@end

@implementation LoginView

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (Person *)person
{
    return [_people count] ? _people[_current] : nil;
}

// the desktop picture at half the screen's size, three box passes approach the demo's 28px gaussian
- (NSImage *)frosted:(NSImage *)picture
{
    return LWFrosted(picture, (int)NSWidth([self bounds]) / 2, (int)NSHeight([self bounds]) / 2);
}

- (void)loadLook
{
    Person *p = [self person];
    NSString *name = personPref(p, @"org.puredarwin.Dock", @"DesktopPicture") ?: @"Sunset";
    NSString *path = [name isAbsolutePath] ? name :
                     [[@"/System/Library/Desktop Pictures" stringByAppendingPathComponent:name] stringByAppendingPathExtension:@"jpg"];
    NSImage *picture = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];

    [_wall release];
    _wall = [[self frosted:picture] retain];
    [_wallFull release];
    _wallFull = nil;
    [_accent release];
    _accent = [LWAccentColor(personPref(p, @".GlobalPreferences", @"AppleAccentColor")) retain];
    _dark = personPref(p, @".GlobalPreferences", @"AppleInterfaceStyle") != nil;
    _clock24 = [personPref(p, @"org.puredarwin.MenuBar", @"Clock24") boolValue];
    [self setNeedsDisplay:YES];
}

- (void)reset
{
    [_password setString:@""];
    [_hint release];
    _hint = nil;
    _hintBad = NO;
    _busy = NO;
    _fade = 0;
    [self setNeedsDisplay:YES];
}

- (void)say:(NSString *)hint bad:(BOOL)bad
{
    [_hint release];
    _hint = [hint copy];
    _hintBad = bad;
    [self setNeedsDisplayInRect:[self entryRect]];
}

// the shake, the spinner and the fade all run off one timer
- (void)animate:(NSTimer *)timer
{
    BOOL running = NO;
    // the shake moves the whole card and the fade dims the clock too, the spinner and the countdown stay in the field band
    BOOL whole = _shakeStart != nil || _fadeStart != nil;

    if (_shakeStart != nil) {
        NSTimeInterval t = -[_shakeStart timeIntervalSinceNow];

        _shake = LWShakeOffset(t);
        if (t >= LW_SHAKE_SECONDS) {
            [_shakeStart release];
            _shakeStart = nil;
        } else {
            running = YES;
        }
    }
    if (_busy) {
        _spin = fmod(_spin + 0.08 * 2 * M_PI, 2 * M_PI);
        running = YES;
    }
    if (_fadeStart != nil) {
        _fade = MIN(1, -[_fadeStart timeIntervalSinceNow] / 0.5);
        running = YES;
    }
    if (_lockedUntil != nil) {
        NSTimeInterval left = [_lockedUntil timeIntervalSinceNow];

        if (left <= 0) {
            [_lockedUntil release];
            _lockedUntil = nil;
            [self say:nil bad:NO];
        } else {
            [self say:[NSString stringWithFormat:NSLocalizedString(@"Too many attempts. Try again in %d s.", @""), (int)ceil(left)] bad:YES];
            running = YES;
        }
    }
    if (whole)
        [self setNeedsDisplay:YES];
    else
        [self setNeedsDisplayInRect:[self entryRect]];
    if (!running) {
        [_animation invalidate];
        _animation = nil;
    }
}

- (void)startAnimating
{
    if (_animation == nil)
        _animation = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60 target:self selector:@selector(animate:) userInfo:nil repeats:YES];
}

- (void)shake
{
    // the hint under the field says it too
    if (motionReduced())
        return;
    [_shakeStart release];
    _shakeStart = [[NSDate date] retain];
    [self startAnimating];
}

- (void)tick:(NSTimer *)timer
{
    [self setNeedsDisplayInRect:[self clockRect]];
}

- (void)viewDidMoveToWindow
{
    if ([self window] != nil && _tick == nil)
        _tick = [NSTimer scheduledTimerWithTimeInterval:10 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
}

- (void)drawCentered:(NSString *)text at:(CGFloat)y attributes:(NSDictionary *)attrs
{
    NSSize size = [text sizeWithAttributes:attrs];

    [text drawAtPoint:NSMakePoint(floor(NSMidX([self bounds]) - size.width / 2), y) withAttributes:attrs];
}

// frosted round control, the demo's glass with its half-pixel edge
- (void)glass:(NSBezierPath *)path
{
    LWGlass(path, _dark);
}

// the wall, its edge bleed and the tint, rendered once at the view's size
- (NSImage *)fullWall
{
    NSSize size = [self bounds].size;
    int w = (int)ceil(size.width), h = (int)ceil(size.height);
    NSBitmapImageRep *rep;

    if (_wallFull != nil && NSEqualSizes([_wallFull size], NSMakeSize(w, h)))
        return _wallFull;
    [_wallFull release];
    _wallFull = nil;
    if (w <= 0 || h <= 0)
        return nil;
    rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4
                                                     hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
                                                  bytesPerRow:w * 4 bitsPerPixel:32] autorelease];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [self drawWallInRect:NSMakeRect(0, 0, w, h)];
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];
    _wallFull = [[NSImage alloc] initWithSize:NSMakeSize(w, h)];
    [_wallFull addRepresentation:rep];
    return _wallFull;
}

// only the dirty part of the cached wall, a copy at 1:1
- (void)drawWallIn:(NSRect)dirty
{
    NSImage *wall = [self fullWall];
    NSRect b = [self bounds];

    if (wall == nil) {
        [self drawWallInRect:b];
        return;
    }
    // the image is unflipped, the view is flipped
    [wall drawInRect:dirty fromRect:NSMakeRect(NSMinX(dirty), NSHeight(b) - NSMaxY(dirty), NSWidth(dirty), NSHeight(dirty))
           operation:NSCompositeCopy fraction:1 respectFlipped:YES hints:nil];
}

- (void)drawWallInRect:(NSRect)b
{

    [LWRGBA(0xd9, 0x77, 0x5a, 1) setFill];
    NSRectFill(b);
    if (_wall != nil) {
        [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
        // drawn past the edges like the demo's inset:-40px, so the soft edge never shows
        [_wall drawInRect:NSInsetRect(b, -20, -20) fromRect:NSZeroRect operation:NSCompositeCopy fraction:1 respectFlipped:YES hints:nil];
    }
    [(_dark ? LWRGBA(10, 6, 8, .42) : LWRGBA(40, 18, 12, .12)) setFill];
    NSRectFillUsingOperation(b, NSCompositeSourceOver);
}

// wi-fi and sound in the top corner, as the menu bar would have them
- (void)drawStatus
{
    NSRect b = [self bounds];
    CGFloat x = NSMaxX(b) - 14 - 16, y = 13;
    NSBezierPath *p = [NSBezierPath bezierPath];

    [NSGraphicsContext saveGraphicsState];
    [LWTextShadow(2, .25) set];
    [LWWhite(1) set];
    // sound: a speaker and two waves
    [p moveToPoint:NSMakePoint(x, y - 3)];
    [p lineToPoint:NSMakePoint(x + 3, y - 3)];
    [p lineToPoint:NSMakePoint(x + 7, y - 6.5)];
    [p lineToPoint:NSMakePoint(x + 7, y + 6.5)];
    [p lineToPoint:NSMakePoint(x + 3, y + 3)];
    [p lineToPoint:NSMakePoint(x, y + 3)];
    [p closePath];
    [p fill];
    for (int i = 0; i < 2; i++) {
        NSBezierPath *w = [NSBezierPath bezierPath];

        [w appendBezierPathWithArcWithCenter:NSMakePoint(x + 7, y) radius:4 + 4 * i startAngle:-45 endAngle:45];
        [w setLineWidth:1.5];
        [w stroke];
    }
    // wi-fi: three arcs over a dot
    x -= 32;
    for (int i = 0; i < 3; i++) {
        NSBezierPath *w = [NSBezierPath bezierPath];

        [w appendBezierPathWithArcWithCenter:NSMakePoint(x + 8, y + 5) radius:3 + 3.5 * i startAngle:225 endAngle:315];
        [w setLineWidth:1.6];
        [w stroke];
    }
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x + 6.6, y + 3.6, 2.8, 2.8)] fill];
    [NSGraphicsContext restoreGraphicsState];
}

- (CGFloat)clockSize
{
    return MIN(104, MAX(64, NSWidth([self bounds]) * 0.11));
}

- (CGFloat)clockTop
{
    NSRect b = [self bounds];

    return floor(NSHeight(b) * (NSHeight(b) <= 560 ? .04 : .09));
}

// the date and time lines with room for their 12px shadows
- (NSRect)clockRect
{
    return NSMakeRect(0, [self clockTop] - 16, NSWidth([self bounds]), 24 + [self clockSize] * 1.3 + 32);
}

- (void)drawClock
{
    NSDate *now = [NSDate date];
    NSDateFormatter *df = [[[NSDateFormatter alloc] init] autorelease];
    CGFloat size = [self clockSize], top = [self clockTop];
    CGFloat alpha = 1 - _fade;
    NSString *date, *time;
    NSDictionary *dateAttrs, *timeAttrs;

    [df setDateFormat:@"EEEE, MMMM d"];
    date = [df stringFromDate:now];
    [df setDateFormat:_clock24 ? @"H:mm" : @"h:mm"];
    time = [df stringFromDate:now];

    dateAttrs = @{ NSFontAttributeName: LWFont(@"Inter-Medium", 19), NSForegroundColorAttributeName: LWWhite(.92 * alpha),
                   NSShadowAttributeName: LWTextShadow(12, .18) };
    timeAttrs = @{ NSFontAttributeName: LWFont(@"Inter-SemiBold", size), NSForegroundColorAttributeName: LWWhite(alpha),
                   NSShadowAttributeName: LWTextShadow(12, .18), NSKernAttributeName: @(-0.02 * size) };
    [self drawCentered:date at:top attributes:dateAttrs];
    [self drawCentered:time at:top + 24 attributes:timeAttrs];
}

- (void)drawFace:(Person *)p in:(NSRect)r alpha:(CGFloat)alpha
{
    // read from disk only when the person changes, not on every redraw
    if (!(_photoPath == p->picture || [_photoPath isEqualToString:p->picture])) {
        [_photo release];
        [_photoPath release];
        _photoPath = [p->picture copy];
        _photo = p->picture ? [[NSImage alloc] initWithContentsOfFile:p->picture] : nil;
    }
    LWDrawFace(r, _photo, p->realName, alpha);
}

// a round glass button with an arrow or the spinner, at the right end of the field
- (void)drawSubmit:(NSRect)r
{
    NSBezierPath *circle = [NSBezierPath bezierPathWithOvalInRect:r];

    if (_busy) {
        NSBezierPath *ring = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, 5, 5)];
        NSBezierPath *arc = [NSBezierPath bezierPath];
        CGFloat deg = _spin * 180 / M_PI;

        [LWWhite(.35) setStroke];
        [ring setLineWidth:2];
        [ring stroke];
        [arc appendBezierPathWithArcWithCenter:NSMakePoint(NSMidX(r), NSMidY(r)) radius:NSWidth(r) / 2 - 5 startAngle:deg endAngle:deg + 90];
        [LWWhite(1) setStroke];
        [arc setLineWidth:2];
        [arc stroke];
        return;
    }
    if ([_password length] == 0)
        return;
    [LWWhite(.28) setFill];
    [circle fill];
    NSBezierPath *arrow = [NSBezierPath bezierPath];
    CGFloat cx = NSMidX(r), cy = NSMidY(r);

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

// the top of the face, name, field and hint block, the demo's grid with 12px between
- (CGFloat)personTop
{
    NSRect b = [self bounds];
    CGFloat bottom = NSHeight(b) * (NSHeight(b) <= 560 ? .18 : .21);
    CGFloat block = 88 + 12 + 21 + 12 + 32 + 12 + 18;

    return floor(NSHeight(b) - bottom - block);
}

// the field, its button and the hint line under it: all a keystroke changes. Full width as the hint is centred
- (NSRect)entryRect
{
    CGFloat y = [self personTop] + 88 + 12 + 21 + 12;

    return NSMakeRect(0, y - 8, NSWidth([self bounds]), 32 + 12 + 18 + 16);
}

- (void)drawPersonIn:(NSRect)dirty
{
    NSRect b = [self bounds];
    Person *p = [self person];
    CGFloat alpha = 1 - _fade, top = [self personTop];
    CGFloat cx = floor(NSMidX(b) + _shake);
    // the face, the name and the arrows to the next person, with their shadows
    BOOL card = NSIntersectsRect(dirty, NSMakeRect(cx - 130, top - 30, 260, 88 + 12 + 21 + 40));
    NSDictionary *nameAttrs = @{ NSFontAttributeName: LWFont(@"Inter-SemiBold", 17), NSForegroundColorAttributeName: LWWhite(alpha),
                                 NSShadowAttributeName: LWTextShadow(3, .25) };
    NSRect face = NSMakeRect(cx - 44, top, 88, 88), field;
    NSString *name;
    NSSize ns;

    if (p == nil) {
        [self drawCentered:NSLocalizedString(@"No accounts yet", @"") at:top + 40 attributes:nameAttrs];
        return;
    }
    if (card) {
        [self drawFace:p in:face alpha:alpha];
        name = p->realName;
        ns = [name sizeWithAttributes:nameAttrs];
        [name drawAtPoint:NSMakePoint(floor(cx - ns.width / 2), top + 88 + 12) withAttributes:nameAttrs];
    }

    // other people are a step away on either side of the photo
    _prevRect = _nextRect = NSZeroRect;
    if ([_people count] > 1) {
        NSDictionary *chev = @{ NSFontAttributeName: LWFont(@"Inter-SemiBold", 22), NSForegroundColorAttributeName: LWWhite(.7 * alpha),
                                NSShadowAttributeName: LWTextShadow(3, .25) };

        _prevRect = NSMakeRect(cx - 44 - 52, top + 28, 32, 32);
        _nextRect = NSMakeRect(cx + 44 + 20, top + 28, 32, 32);
        if (card)
            [@"‹" drawAtPoint:NSMakePoint(NSMinX(_prevRect) + 11, NSMinY(_prevRect) + 2) withAttributes:chev];
        if (card)
            [@"›" drawAtPoint:NSMakePoint(NSMinX(_nextRect) + 11, NSMinY(_nextRect) + 2) withAttributes:chev];
    }

    field = NSMakeRect(cx - 110, top + 88 + 12 + 21 + 12, 220, 32);
    _fieldRect = field;
    _submitRect = NSMakeRect(NSMaxX(field) - 4 - 24, NSMinY(field) + 4, 24, 24);
    if (!NSIntersectsRect(dirty, [self entryRect]))
        return;
    LWDrawField(field, _password, _placeholder ?: NSLocalizedString(@"Enter Password", @""), YES, _accent, _dark, alpha, 32);

    [self drawSubmit:_submitRect];

    if (_hint != nil) {
        NSDictionary *hintAttrs = @{ NSFontAttributeName: LWFont(@"Inter-Regular", 12),
                                     NSForegroundColorAttributeName: _hintBad ? LWRGBA(0xff, 0xd0, 0xcc, alpha) : LWWhite(.78 * alpha),
                                     NSShadowAttributeName: LWTextShadow(2, .25) };

        [self drawCentered:_hint at:NSMaxY(field) + 12 attributes:hintAttrs];
    }
}

- (void)drawPowerSymbol:(int)which in:(NSRect)r
{
    NSBezierPath *p = [NSBezierPath bezierPath];
    NSPoint c = NSMakePoint(NSMidX(r), NSMidY(r));

    [p setLineWidth:1.6];
    [p setLineCapStyle:NSRoundLineCapStyle];
    if (which == 0) {
        // a crescent: the outer arc of one circle back along a smaller one
        NSBezierPath *moon = [NSBezierPath bezierPath];

        [moon appendBezierPathWithArcWithCenter:c radius:6.5 startAngle:-60 endAngle:240 clockwise:NO];
        [moon appendBezierPathWithArcWithCenter:NSMakePoint(c.x + 3.2, c.y - 2.6) radius:4.6 startAngle:200 endAngle:-20 clockwise:YES];
        [moon closePath];
        [LWWhite(1) setFill];
        [moon fill];
        return;
    }
    if (which == 1) {
        // restart: most of a circle with an arrowhead
        [p appendBezierPathWithArcWithCenter:c radius:6.5 startAngle:-60 endAngle:240 clockwise:NO];
        [p moveToPoint:NSMakePoint(c.x + 6.5, c.y - 9)];
        [p lineToPoint:NSMakePoint(c.x + 3.5, c.y - 5.6)];
        [p lineToPoint:NSMakePoint(c.x + 7.5, c.y - 4)];
    } else {
        // shut down: the power symbol
        [p appendBezierPathWithArcWithCenter:c radius:6.5 startAngle:-55 endAngle:235 clockwise:NO];
        [p moveToPoint:NSMakePoint(c.x, c.y - 8.5)];
        [p lineToPoint:NSMakePoint(c.x, c.y - 1)];
    }
    [LWWhite(1) setStroke];
    [p stroke];
}

- (void)drawPower
{
    NSRect b = [self bounds];
    NSArray *labels = @[ NSLocalizedString(@"Sleep", @""), NSLocalizedString(@"Restart", @""), NSLocalizedString(@"Shut Down", @"") ];
    NSDictionary *attrs = @{ NSFontAttributeName: LWFont(@"Inter-Regular", 12), NSForegroundColorAttributeName: LWWhite(1),
                             NSShadowAttributeName: LWTextShadow(2, .25) };
    CGFloat widths[3], total = 2 * 34, x, y = floor(NSHeight(b) * .95 - 36 - 6 - 15);

    // the demo's flex row: each button as wide as its label, 34px between them
    for (int i = 0; i < 3; i++) {
        widths[i] = MAX(36, ceil([labels[i] sizeWithAttributes:attrs].width));
        total += widths[i];
    }
    x = floor(NSMidX(b) - total / 2);
    for (int i = 0; i < 3; i++) {
        NSRect circle = NSMakeRect(floor(x + widths[i] / 2 - 18), y, 36, 36);
        NSSize ls = [labels[i] sizeWithAttributes:attrs];

        x += widths[i] + 34;

        _powerRects[i] = NSUnionRect(circle, NSMakeRect(NSMidX(circle) - ls.width / 2, NSMaxY(circle) + 6, ls.width, ls.height));
        [self glass:[NSBezierPath bezierPathWithOvalInRect:circle]];
        [self drawPowerSymbol:i in:circle];
        [labels[i] drawAtPoint:NSMakePoint(floor(NSMidX(circle) - ls.width / 2), NSMaxY(circle) + 6) withAttributes:attrs];
    }
}

- (NSRect)hostRect
{
    return NSMakeRect(0, NSHeight([self bounds]) - 44, NSWidth([self bounds]) / 2, 44);
}

- (void)drawHost
{
    // the plist read and the host name lookup once, not on every redraw
    if (_hostText == nil) {
        NSDictionary *sv = [NSDictionary dictionaryWithContentsOfFile:@"/System/Library/CoreServices/SystemVersion.plist"];
        NSString *host = [[[NSProcessInfo processInfo] hostName] componentsSeparatedByString:@"."][0];

        _hostText = [[NSString stringWithFormat:@"%@ %@ · %@", sv[@"ProductName"] ?: @"PureDarwin",
                                                sv[@"ProductUserVisibleVersion"] ?: sv[@"ProductVersion"] ?: @"", host ?: @"puredarwin"] retain];
    }
    NSString *text = _hostText;
    NSDictionary *attrs = @{ NSFontAttributeName: LWFont(@"Inter-Regular", 11), NSForegroundColorAttributeName: LWWhite(.78),
                             NSShadowAttributeName: LWTextShadow(2, .25) };

    [text drawAtPoint:NSMakePoint(14, NSHeight([self bounds]) - 12 - 13) withAttributes:attrs];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];

    // only what the dirty rect touches: a keystroke repaints the field band, not the clock and its shadows
    [self drawWallIn:dirty];
    if (NSIntersectsRect(dirty, NSMakeRect(NSMaxX(b) - 100, 0, 100, 36)))
        [self drawStatus];
    if (NSIntersectsRect(dirty, [self clockRect]))
        [self drawClock];
    [self drawPersonIn:dirty];
    if (NSIntersectsRect(dirty, NSMakeRect(0, floor(NSHeight(b) * .95 - 36 - 6 - 15) - 16, NSWidth(b), 36 + 6 + 15 + 32)))
        [self drawPower];
    if (NSIntersectsRect(dirty, [self hostRect]))
        [self drawHost];
}

- (Hit)hitAt:(NSPoint)p
{
    if (NSPointInRect(p, NSInsetRect(_submitRect, -4, -4)) && [_password length] > 0)
        return HitSubmit;
    if (NSPointInRect(p, _prevRect))
        return HitPrev;
    if (NSPointInRect(p, _nextRect))
        return HitNext;
    if (NSPointInRect(p, _fieldRect))
        return HitField;
    for (int i = 0; i < 3; i++) {
        if (NSPointInRect(p, _powerRects[i]))
            return (Hit)(HitSleep + i);
    }
    return HitNone;
}

- (void)choose:(NSInteger)step
{
    if ([_people count] < 2 || _busy)
        return;
    _current = (_current + [_people count] + step) % [_people count];
    _tries = 0;
    [self reset];
    [self loadLook];
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    switch ([self hitAt:p]) {
    case HitSubmit: [_target performSelector:_action withObject:self]; break;
    case HitPrev: [self choose:-1]; break;
    case HitNext: [self choose:1]; break;
    case HitSleep: [_target performSelector:@selector(sleep:) withObject:self]; break;
    case HitRestart: [_target performSelector:@selector(restart:) withObject:self]; break;
    case HitShutDown: [_target performSelector:@selector(shutDown:) withObject:self]; break;
    default: break;
    }
}

- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event characters];
    unichar c = [chars length] ? [chars characterAtIndex:0] : 0;

    if (_busy || _lockedUntil != nil)
        return;
    if (c == '\r' || c == 3) {
        [_target performSelector:_action withObject:self];
    } else if (c == 127 || c == 8) {
        if ([_password length])
            [_password deleteCharactersInRange:NSMakeRange([_password length] - 1, 1)];
    } else if (c == 27) {
        [_password setString:@""];
    } else if (c == NSLeftArrowFunctionKey && [_password length] == 0) {
        [self choose:-1];
        return;
    } else if (c == NSRightArrowFunctionKey && [_password length] == 0) {
        [self choose:1];
        return;
    } else if (c >= 0x20 && c < 0xf700 && [_password length] < 256) {
        [_password appendString:chars];
    } else {
        return;
    }
    if (!_hintBad || _lockedUntil == nil)
        [self say:nil bad:NO];
    [self setNeedsDisplayInRect:[self entryRect]];
}

@end

// a borderless window never becomes key on its own, the login screen has to take the keyboard
@interface LoginWindow : NSWindow
@end

@implementation LoginWindow
- (BOOL)canBecomeKeyWindow
{
    return YES;
}

- (BOOL)canBecomeMainWindow
{
    return YES;
}
@end

// the other screens show the login wall too, so nothing of the last session or the bare framebuffer shows there
@interface LoginBackdrop : NSView {
@public
    LoginView *_login;
}
@end

@implementation LoginBackdrop
- (BOOL)isOpaque
{
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    [_login drawWallInRect:[self bounds]];
}
@end

@interface LoginController : NSObject {
    NSWindow *_window;
    LoginView *_view;
    NSMutableArray *_backdrops;
    pid_t _session;
    dispatch_source_t _watch, _usersWatch;
    uid_t _sessionUid;
    // first boot: 1 while the password is chosen, 2 while it is confirmed
    int _setup;
    NSString *_chosen;
    // the fingerprint check running in the background, and when to start the next one
    int _fpCancel[2];
    BOOL _fpRunning;
    NSString *_fpArmed;
    NSDate *_fpNext;
    // what every process of the session carries in its environment
    char _mark[64];
    dispatch_source_t _ending;
    PowerAsk *_powerAsk;
}
@end

// a process belongs to the session when its environment holds the session's mark
static BOOL hasMark(pid_t pid, const char *mark)
{
    static char *buf;
    static size_t cap;
    int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid };
    size_t len, want = strlen(mark);
    int argc;
    char *p, *end;

    if (buf == NULL) {
        int m[2] = { CTL_KERN, KERN_ARGMAX }, argmax = 0;
        size_t size = sizeof(argmax);

        cap = sysctl(m, 2, &argmax, &size, NULL, 0) == 0 && argmax > 0 ? (size_t)argmax : 256 * 1024;
        buf = malloc(cap);
        if (buf == NULL)
            return NO;
    }
    len = cap;
    if (sysctl(mib, 3, buf, &len, NULL, 0) != 0 || len < sizeof(argc))
        return NO;
    memcpy(&argc, buf, sizeof(argc));
    p = buf + sizeof(argc);
    end = buf + len;
    // the executable's path and its padding, the arguments, then the environment
    while (p < end && *p)
        p++;
    while (p < end && !*p)
        p++;
    for (; p < end && argc > 0; argc--)
        p += strnlen(p, end - p) + 1;
    while (p < end && *p) {
        size_t n = strnlen(p, end - p);

        if (n == want && memcmp(p, mark, n) == 0)
            return YES;
        p += n + 1;
    }
    return NO;
}

// sends sig to every process of the session and returns how many are left, sig 0 only counts them
static int signalSession(uid_t uid, pid_t sid, const char *mark, int sig)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_UID, (int)uid };
    struct kinfo_proc *procs;
    size_t len = 0;
    int left = 0;

    if (uid == 0 || sysctl(mib, 4, NULL, &len, NULL, 0) != 0)
        return 0;
    len += 32 * sizeof(*procs);
    procs = malloc(len);
    if (procs == NULL)
        return 0;
    if (sysctl(mib, 4, procs, &len, NULL, 0) != 0) {
        free(procs);
        return 0;
    }
    for (size_t i = 0; i < len / sizeof(*procs); i++) {
        pid_t pid = procs[i].kp_proc.p_pid;

        // the person's launchd outlives the session, as it does on macOS
        if (pid <= 1 || pid == getpid() || procs[i].kp_proc.p_stat == SZOMB ||
            strcmp(procs[i].kp_proc.p_comm, "launchd") == 0)
            continue;
        if ((sid > 0 && getsid(pid) == sid) || hasMark(pid, mark)) {
            if (sig != 0)
                kill(pid, sig);
            left++;
        }
    }
    free(procs);
    return left;
}

// the kernel's list of who is logged in at the screen, IOKit drivers let that person use the screen's own controls.
// The keys are xnu's kIOConsoleSession names, no account means the login screen is up
static void tellKernelWhoIsHere(NSString *account, uid_t uid)
{
    NSArray *users = account == nil ? @[] : @[@{
        @"kCGSSessionUserNameKey": account,
        @"kCGSSessionUserIDKey": @(uid),
        @"kCGSSessionOnConsoleKey": @YES,
        @"kCGSessionLoginDoneKey": @YES,
    }];
    io_service_t resources = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("IOResources"));

    if (resources == IO_OBJECT_NULL)
        return;
    kern_return_t kr = IORegistryEntrySetCFProperty(resources, CFSTR("IOConsoleUsers"), (CFTypeRef)users);
    if (kr != KERN_SUCCESS)
        fprintf(stderr, "loginwindow: the kernel did not take the console user (0x%x)\n", kr);
    IOObjectRelease(resources);
}

@implementation LoginController

- (NSString *)socketPath
{
    NSString *dir = [[[NSProcessInfo processInfo] environment] objectForKey:@"XDG_RUNTIME_DIR"] ?: @"/var/run/user/0";
    NSString *display = [[[NSProcessInfo processInfo] environment] objectForKey:@"WAYLAND_DISPLAY"] ?: @"wayland-0";

    return [display isAbsolutePath] ? display : [dir stringByAppendingPathComponent:display];
}

// the compositor's socket is lent to the person for the length of their session
- (void)lendDisplayTo:(uid_t)uid gid:(gid_t)gid
{
    NSString *socket = [self socketPath];

    chmod([[socket stringByDeletingLastPathComponent] fileSystemRepresentation], uid == 0 ? 0700 : 0711);
    chown([socket fileSystemRepresentation], uid, gid);
    // the compositor ends the X server of whoever had it before
    notify_post("org.puredarwin.session.display");
}

- (void)rememberPerson:(Person *)p
{
    NSDictionary *prefs = @{ @"lastUserName": p->account };

    [prefs writeToFile:LOGIN_PREFS atomically:YES];
}

// Log Out as on macOS: every app of the session is asked to quit, whatever is left after a few seconds is
// killed, and only then does done run. sid is the session's setsid, 0 when unknown
- (void)endSessionOf:(uid_t)uid sid:(pid_t)sid mark:(const char *)mark then:(void (^)(void))done
{
    __block int ticks = 0;
    char *m = strdup(mark);

    if (m == NULL || signalSession(uid, sid, m, SIGTERM) == 0) {
        free(m);
        done();
        return;
    }
    done = [done copy];
    _ending = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(_ending, dispatch_time(DISPATCH_TIME_NOW, 250 * NSEC_PER_MSEC), 250 * NSEC_PER_MSEC,
                              50 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(_ending, ^{
        ticks++;
        // five seconds to quit, then two more for the kill to land
        int left = signalSession(uid, sid, m, ticks == 20 ? SIGKILL : 0);

        if (left > 0 && ticks < 28)
            return;
        if (left > 0)
            fprintf(stderr, "loginwindow: %d processes of the session would not end\n", left);
        dispatch_source_cancel(_ending);
        dispatch_release(_ending);
        _ending = NULL;
        free(m);
        done();
        [done release];
    });
    dispatch_resume(_ending);
}

- (void)sessionEnded
{
    int status;

    if (_watch != NULL) {
        dispatch_source_cancel(_watch);
        dispatch_release(_watch);
        _watch = NULL;
    }
    if (_ending != NULL)
        return;
    waitpid(_session, &status, WNOHANG);
    [self endSessionOf:_sessionUid sid:_session mark:_mark then:^{
        _session = 0;
        _mark[0] = '\0';
        unlink(SESSION_FILE);
        [self showLogin];
    }];
}

// one backdrop window per screen the login window isn't on, rebuilt when screens come and go
- (void)rebuildBackdrops
{
    BOOL shown = [_window isVisible];

    for (NSWindow *w in _backdrops)
        [w orderOut:nil];
    [_backdrops removeAllObjects];
    if (_backdrops == nil)
        _backdrops = [[NSMutableArray alloc] init];
    for (NSScreen *s in [NSScreen screens]) {
        NSRect f = [s frame];
        NSWindow *w;
        LoginBackdrop *v;

        if (NSWidth(f) < 100 || NSEqualRects(f, [_window frame]))
            continue;
        w = [[NSWindow alloc] initWithContentRect:f styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
        v = [[LoginBackdrop alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(f), NSHeight(f))];
        v->_login = _view;
        // just under the login window's level: still over everything else, but not a screen saver level window,
        // which would take the keyboard away from the password field
        [w setLevel:NSScreenSaverWindowLevel - 1];
        [w setContentView:v];
        [w setReleasedWhenClosed:NO];
        [v release];
        [_backdrops addObject:w];
        [w release];
        if (shown)
            [w orderFront:nil];
    }
}

- (void)showBackdrops:(BOOL)show
{
    for (NSWindow *w in _backdrops) {
        if (show) {
            [[w contentView] setNeedsDisplay:YES];
            [w orderFront:nil];
        } else {
            [w orderOut:nil];
        }
    }
}

- (void)screensChanged:(NSNotification *)note
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (NSWidth(screen) >= 100 && !NSEqualRects(screen, [_window frame])) {
        [_window setFrame:screen display:NO];
        [_view setFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
        [_view setNeedsDisplay:YES];
    }
    [self rebuildBackdrops];
}

- (void)showLogin
{
    SCDynamicStoreSetConsoleUser(NULL, NULL, 0, 0);
    tellKernelWhoIsHere(nil, 0);
    [self lendDisplayTo:0 gid:0];
    typeAsUsual();
    [_view reset];
    [_view loadLook];
    [self showBackdrops:YES];
    [_window orderFront:nil];
    [_window makeKeyWindow];
    [_window makeFirstResponder:_view];
}

// the child runs their session through gui-session, which becomes the person, so nothing of root's state comes along
- (BOOL)startSessionFor:(Person *)p
{
    // a login session is never root's
    if (p->uid == 0)
        return NO;
    NSString *runtime = [NSString stringWithFormat:@"/var/run/user/%u", (unsigned)p->uid];
    NSString *display = [self socketPath];
    const char *user = [p->account UTF8String], *home = [p->home fileSystemRepresentation];
    char envHome[1100], envUser[300], envLogname[300], envShell[1100], envRuntime[200], envDisplay[1100], envX11[32];
    char uid[16];
    const char *x11 = getenv("DISPLAY");
    char *envp[11], *argv[] = { (char *)GUI_SESSION, (char *)"-u", uid, (char *)USER_SESSION, NULL };
    pid_t pid;

    mkdir("/var/run/user", 0755);
    mkdir([runtime fileSystemRepresentation], 0700);
    chown([runtime fileSystemRepresentation], p->uid, p->gid);
    chmod([runtime fileSystemRepresentation], 0700);
    [self lendDisplayTo:p->uid gid:p->gid];
    // the session's display is also the person's default one, an app that lost WAYLAND_DISPLAY on the way still
    // finds the compositor in their own runtime dir as libwayland, SDL and GTK look for it
    NSString *link = [runtime stringByAppendingPathComponent:@"wayland-0"];
    if (![display isEqualToString:link]) {
        unlink([link fileSystemRepresentation]);
        if (symlink([display fileSystemRepresentation], [link fileSystemRepresentation]) == 0)
            lchown([link fileSystemRepresentation], p->uid, p->gid);
    }

    snprintf(envHome, sizeof(envHome), "HOME=%s", home);
    snprintf(envUser, sizeof(envUser), "USER=%s", user);
    snprintf(envLogname, sizeof(envLogname), "LOGNAME=%s", user);
    snprintf(envShell, sizeof(envShell), "SHELL=%s", [p->shell fileSystemRepresentation]);
    snprintf(envRuntime, sizeof(envRuntime), "XDG_RUNTIME_DIR=%s", [runtime fileSystemRepresentation]);
    snprintf(envDisplay, sizeof(envDisplay), "WAYLAND_DISPLAY=%s", [display fileSystemRepresentation]);
    envp[0] = envHome;
    envp[1] = envUser;
    envp[2] = envLogname;
    envp[3] = envShell;
    envp[4] = (char *)"PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin";
    envp[5] = envRuntime;
    envp[6] = envDisplay;
    envp[7] = (char *)"LANG=en_US.UTF-8";
    snprintf(_mark, sizeof(_mark), SESSION_KEY "%08x%08x", arc4random(), arc4random());
    envp[8] = _mark;
    envp[9] = envp[10] = NULL;
    if (x11 != NULL) {
        snprintf(envX11, sizeof(envX11), "DISPLAY=%s", x11);
        envp[9] = envX11;
    }
    snprintf(uid, sizeof(uid), "%u", (unsigned)p->uid);

    pid = fork();
    if (pid < 0) {
        [self lendDisplayTo:0 gid:0];
        return NO;
    }
    if (pid == 0) {
        // its own session and process group, so Log Out can end everything it started
        for (int fd = 3; fd < 1024; fd++)
            close(fd);
        setsid();
        // gui-session looks the person's launchd up as root, then becomes them for the session
        execve(GUI_SESSION, argv, envp);
        _exit(127);
    }
    _session = pid;
    _sessionUid = p->uid;
    // a loginwindow started after this one dies ends the session from here
    FILE *f = fopen(SESSION_FILE, "w");
    if (f != NULL) {
        fprintf(f, "%u %d %s\n", (unsigned)p->uid, (int)pid, _mark);
        fclose(f);
    }
    // the console user is who diskarbitrationd mounts new media for
    SCDynamicStoreSetConsoleUser(NULL, user, p->uid, p->gid);
    tellKernelWhoIsHere(p->account, p->uid);
    _watch = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)pid, DISPATCH_PROC_EXIT, dispatch_get_main_queue());
    dispatch_source_set_event_handler(_watch, ^{ [self sessionEnded]; });
    dispatch_resume(_watch);
    return YES;
}

- (void)finishLogin:(Person *)p
{
    [_window orderOut:nil];
    [self showBackdrops:NO];
    [_view->_fadeStart release];
    _view->_fadeStart = nil;
    // nothing animates on the hidden screen while the person works
    _view->_busy = NO;
    [_view->_animation invalidate];
    _view->_animation = nil;
    if (![self startSessionFor:p]) {
        [self sessionEnded];
        [_view say:NSLocalizedString(@"The session couldn't start.", @"") bad:YES];
    }
}

- (void)checkPassword:(Person *)p
{
    CFMutableDictionaryRef rec = pda_copy_user([p->account UTF8String]);
    BOOL ok = rec != NULL && pda_check_password(rec, [_view->_password UTF8String]);

    if (rec)
        CFRelease(rec);
    [_view->_password setString:@""];
    _view->_busy = NO;
    if (ok) {
        NSString *account = [[p->account copy] autorelease];

        // a correct password ends any fingerprint check and clears the run of failed ones
        [self cancelFingerprint];
        [_fpNext release];
        _fpNext = nil;
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            fp_password_ok([account UTF8String]);
        });
        _view->_tries = 0;
        [self rememberPerson:p];
        _view->_busy = YES;
        _view->_fadeStart = [[NSDate date] retain];
        [_view startAnimating];
        [self performSelector:@selector(finishLogin:) withObject:p afterDelay:0.55];
        return;
    }
    _view->_tries++;
    [_view shake];
    if (_view->_tries >= 3)
        [_view say:[NSString stringWithFormat:NSLocalizedString(@"Incorrect password. It's the one you chose for %@.", @""), p->account] bad:YES];
    else
        [_view say:NSLocalizedString(@"Incorrect password", @"") bad:YES];
    // past three tries each further one waits longer, up to half a minute
    if (_view->_tries > 3) {
        NSTimeInterval wait = MIN(30, pow(2, _view->_tries - 3));

        _view->_lockedUntil = [[NSDate dateWithTimeIntervalSinceNow:wait] retain];
        [_view startAnimating];
    }
}

// Fingerprints: when the shown account has a finger enrolled, fingerprintd checks a swipe in the background
// while the password field stays live. Only fingerprintd's explicit match for that same account logs in;
// any error, timeout, lockout or a missing service leaves the password as the way in.
- (void)cancelFingerprint
{
    if (_fpRunning && _fpCancel[1] >= 0)
        write(_fpCancel[1], "x", 1);
}

- (void)fingerprintDone:(NSString *)account match:(BOOL)match result:(NSString *)result had:(BOOL)had
{
    Person *p = [_view person];
    BOOL same = p != nil && [p->account isEqualToString:account] && !_view->_busy && _session == 0 && _setup == 0 &&
        [_window isVisible];
    NSTimeInterval again = 30;

    close(_fpCancel[0]);
    close(_fpCancel[1]);
    _fpCancel[0] = _fpCancel[1] = -1;
    _fpRunning = NO;
    if (had && match && same) {
        _view->_tries = 0;
        [_view->_password setString:@""];
        [self rememberPerson:p];
        _view->_busy = YES;
        _view->_fadeStart = [[NSDate date] retain];
        [_view startAnimating];
        [self performSelector:@selector(finishLogin:) withObject:p afterDelay:0.55];
        return;
    }
    if (had && [result isEqualToString:@"nomatch"]) {
        if (same)
            [_view say:NSLocalizedString(@"Fingerprint not recognized", @"") bad:YES];
        again = 2;
    } else if (had && [result isEqualToString:@"locked"]) {
        if (same)
            [_view say:NSLocalizedString(@"Too many fingerprint tries. Use your password.", @"") bad:YES];
        again = 24 * 3600;
    } else if (had && ([result isEqualToString:@"retry"] || [result isEqualToString:@"busy"])) {
        again = 2;
    }
    [_fpNext release];
    _fpNext = [[NSDate dateWithTimeIntervalSinceNow:again] retain];
}

- (void)startFingerprint:(Person *)p
{
    NSString *account = [[p->account copy] autorelease];
    int cancel;

    if (pipe(_fpCancel) != 0) {
        _fpCancel[0] = _fpCancel[1] = -1;
        return;
    }
    fcntl(_fpCancel[0], F_SETFD, FD_CLOEXEC);
    fcntl(_fpCancel[1], F_SETFD, FD_CLOEXEC);
    cancel = _fpCancel[0];
    _fpRunning = YES;
    [_fpArmed release];
    _fpArmed = [account retain];
    [account retain];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        char result[32] = "", prompt[256] = "";
        // the reader's own sentence: swipe or press, said the way that reader needs it
        BOOL had = fp_has_finger([account UTF8String]) != 0 && fp_prompt(prompt, sizeof(prompt)) == 0;
        BOOL match = NO;

        if (had) {
            NSString *text = [[NSString alloc] initWithUTF8String:prompt];
            dispatch_async(dispatch_get_main_queue(), ^{
                Person *now = [_view person];
                if (_fpRunning && now != nil && [now->account isEqualToString:account] && !_view->_busy)
                    [_view say:text bad:NO];
                [text release];
            });
            match = fp_verify_result([account UTF8String], 40, cancel, result, sizeof(result)) != 0;
        }
        NSString *r = [[NSString alloc] initWithUTF8String:result];
        dispatch_async(dispatch_get_main_queue(), ^{
            [self fingerprintDone:account match:match result:r had:had];
            [r release];
            [account release];
        });
    });
}

- (void)fingerprintTick:(NSTimer *)timer
{
    Person *p = [_view person];
    BOOL idle = p != nil && _session == 0 && _setup == 0 && !_view->_busy && [_window isVisible];

    if (_fpRunning) {
        if (!idle || ![p->account isEqualToString:_fpArmed])
            [self cancelFingerprint];
        return;
    }
    if (!idle)
        return;
    if ([p->account isEqualToString:_fpArmed] && _fpNext != nil && [_fpNext timeIntervalSinceNow] > 0)
        return;
    [self startFingerprint:p];
}

- (void)submit:(LoginView *)view
{
    Person *p = [view person];

    if (_setup != 0 && p != nil && !view->_busy) {
        [self setupStep:p];
        return;
    }
    if (p == nil || view->_busy || view->_lockedUntil != nil)
        return;
    view->_busy = YES;
    [view startAnimating];
    [view setNeedsDisplay:YES];
    // the spinner draws once before the key derivation takes the main thread
    [self performSelector:@selector(checkPassword:) withObject:p afterDelay:0.05];
}

- (void)power:(const char *)flag
{
    char *argv[] = { (char *)"/bin/shutdown", (char *)flag, NULL };
    pid_t pid;

    if (posix_spawn(&pid, argv[0], NULL, NULL, argv, environ) != 0)
        [_view say:NSLocalizedString(@"That isn't available right now.", @"") bad:YES];
}

- (void)sleep:(id)sender
{
    [_view say:NSLocalizedString(@"Sleep isn't available on this computer yet.", @"") bad:NO];
}

- (void)restart:(id)sender
{
    [self power:"-r"];
}

- (void)shutDown:(id)sender
{
    [self power:"-h"];
}

// people added or removed while the screen is up show at once, the selection stays on the same account
- (void)reloadPeople
{
    Person *cur = [_view person];
    NSString *was = cur != nil ? [[cur->account retain] autorelease] : nil;
    NSArray *people = loadPeople();
    NSUInteger keep = 0;

    for (NSUInteger i = 0; i < [people count]; i++) {
        if ([((Person *)people[i])->account isEqualToString:was])
            keep = i;
    }
    [_view->_people release];
    _view->_people = [people retain];
    if (keep != _view->_current && !_view->_busy) {
        _view->_current = keep;
        [_view reset];
        [_view loadLook];
    }
    _view->_current = MIN(_view->_current, [people count] ? [people count] - 1 : 0);
    [_view setNeedsDisplay:YES];
}

// PowerAsk's owner: how the question looks and where it is shown
- (uid_t)sessionPerson
{
    return _session != 0 ? _sessionUid : 0;
}

- (Person *)personOnScreen
{
    for (Person *p in _view->_people) {
        if (_session != 0 && p->uid == _sessionUid)
            return p;
    }
    return [_view person];
}

- (BOOL)darkLook
{
    return personPref([self personOnScreen], @".GlobalPreferences", @"AppleInterfaceStyle") != nil;
}

- (int)accentNumber
{
    id v = personPref([self personOnScreen], @".GlobalPreferences", @"AppleAccentColor");

    return [v respondsToSelector:@selector(intValue)] ? [v intValue] : 4;
}

// its apps are asked to quit as on Log Out, then the machine goes down. pdpowerd waits for it when a press of the
// power button began this, and does it alone if it takes too long
- (void)goDown:(BOOL)restart
{
    const char *flag = restart ? "-r" : "-h";

    if (_session == 0 && _ending == NULL) {
        sync();
        [self power:flag];
        return;
    }
    // somebody is logging out just now
    if (_ending != NULL) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{ [self goDown:restart]; });
        return;
    }
    if (_watch != NULL) {
        dispatch_source_cancel(_watch);
        dispatch_release(_watch);
        _watch = NULL;
    }
    [self endSessionOf:_sessionUid sid:_session mark:_mark then:^{
        _session = 0;
        _mark[0] = '\0';
        unlink(SESSION_FILE);
        sync();
        [self power:flag];
    }];
}

// every add, delete and rewrite renames a plist into the users folder, which writes the folder
- (void)watchUsers
{
    int fd = open(PDA_USERS, O_EVTONLY);

    if (fd < 0)
        return;
    _usersWatch = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, fd,
                                         DISPATCH_VNODE_WRITE | DISPATCH_VNODE_EXTEND | DISPATCH_VNODE_LINK, dispatch_get_main_queue());
    dispatch_source_set_event_handler(_usersWatch, ^{
        [self reloadPeople];
    });
    dispatch_source_set_cancel_handler(_usersWatch, ^{
        close(fd);
    });
    dispatch_resume(_usersWatch);
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSRect screen = [[NSScreen mainScreen] frame];
    NSString *last = [NSDictionary dictionaryWithContentsOfFile:LOGIN_PREFS][@"lastUserName"];
    NSArray *people = loadPeople();

    if (NSWidth(screen) < 100)
        screen = NSMakeRect(0, 0, 1280, 800);
    _view = [[LoginView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
    _view->_people = [people retain];
    _view->_password = [[NSMutableString alloc] init];
    _view->_target = self;
    _view->_action = @selector(submit:);
    for (NSUInteger i = 0; i < [people count]; i++) {
        if ([((Person *)people[i])->account isEqualToString:last])
            _view->_current = i;
    }
    [_view loadLook];

    _window = [[LoginWindow alloc] initWithContentRect:screen styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [_window setLevel:NSScreenSaverWindowLevel];
    [_window setContentView:_view];
    [_window makeFirstResponder:_view];
    [self rebuildBackdrops];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screensChanged:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    // after a crash the kernel still has the person of the last session
    tellKernelWhoIsHere(nil, 0);
    [self watchUsers];
    _powerAsk = [[PowerAsk alloc] initWithOwner:(id<PowerAskOwner>)self];
    keepBrightness();
    _fpCancel[0] = _fpCancel[1] = -1;
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(fingerprintTick:) userInfo:nil repeats:YES];
    [self endLeftoverSession];
}

// a session the last loginwindow started is still running when this one comes up after a crash,
// it ends before the login screen shows so none of its windows stay over it
- (void)endLeftoverSession
{
    unsigned uid = 0;
    int sid = 0;
    char mark[64] = "";
    FILE *f = fopen(SESSION_FILE, "r");

    if (f != NULL) {
        if (fscanf(f, "%u %d %63s", &uid, &sid, mark) != 3)
            uid = 0;
        fclose(f);
    }
    if (uid != 0)
        fprintf(stderr, "loginwindow: ending the session left by the last loginwindow\n");
    [self endSessionOf:(uid_t)uid sid:(pid_t)sid mark:mark then:^{
        unlink(SESSION_FILE);
        [self showBackdrops:YES];
        [_window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        [self autoLogin];
    }];
}

- (void)setupPrompt:(int)step hint:(NSString *)hint bad:(BOOL)bad
{
    _setup = step;
    [_view->_placeholder release];
    _view->_placeholder = [(step == 1 ? NSLocalizedString(@"New Password", @"") : NSLocalizedString(@"Verify Password", @"")) retain];
    [_view->_password setString:@""];
    [_view say:hint bad:bad];
    [_view setNeedsDisplay:YES];
}

// the first boot's password, set the way passwd and dscl set it, then the session starts
- (void)setupStep:(Person *)p
{
    NSString *typed = [[_view->_password copy] autorelease];
    CFMutableDictionaryRef rec;
    int ok, fd;

    if (_setup == 1) {
        if ([typed length] == 0) {
            [_view shake];
            return;
        }
        [_chosen release];
        _chosen = [typed retain];
        [self setupPrompt:2 hint:NSLocalizedString(@"Type it again to verify.", @"") bad:NO];
        return;
    }
    if (![typed isEqualToString:_chosen]) {
        [_view shake];
        [self setupPrompt:1 hint:NSLocalizedString(@"The passwords don't match.", @"") bad:YES];
        return;
    }
    if (pda_lock() != 0)
        NSLog(@"loginwindow: the account database can't be locked");
    rec = pda_copy_user([p->account UTF8String]);
    ok = rec != NULL && pda_set_password(rec, [_chosen UTF8String]) == 0 && pda_write_user(rec) == 0;
    pda_unlock();
    if (rec)
        CFRelease(rec);
    [_chosen release];
    _chosen = nil;
    if (!ok) {
        [self setupPrompt:1 hint:NSLocalizedString(@"The password couldn't be saved.", @"") bad:YES];
        return;
    }
    fd = open(SETUP_DONE, O_WRONLY | O_CREAT, 0644);
    if (fd >= 0)
        close(fd);
    fd = open(AUTOLOGIN_DONE, O_WRONLY | O_CREAT, 0644);
    if (fd >= 0)
        close(fd);
    _setup = 0;
    [_view->_placeholder release];
    _view->_placeholder = nil;
    [_view->_password setString:@""];
    [self rememberPerson:p];
    [self finishLogin:p];
}

// test images only: boot-arg pd_test_password=PW sets the startup account's first password and marks setup done,
// so automated runs get past first boot. Without the boot-arg nothing changes
- (BOOL)presetSetupFor:(Person *)p
{
    static const char key[] = "pd_test_password=";
    char args[1024], pw[128];
    size_t len = sizeof(args) - 1, n;
    const char *v;
    CFMutableDictionaryRef rec;
    int ok, fd;

    if (sysctlbyname("kern.bootargs", args, &len, NULL, 0) != 0)
        return NO;
    args[len] = '\0';
    for (v = args; (v = strstr(v, key)) != NULL; v += 1)
        if (v == args || v[-1] == ' ')
            break;
    if (v == NULL)
        return NO;
    v += sizeof(key) - 1;
    n = strcspn(v, " ");
    if (n == 0 || n >= sizeof(pw))
        return NO;
    memcpy(pw, v, n);
    pw[n] = '\0';
    if (pda_lock() != 0)
        NSLog(@"loginwindow: the account database can't be locked");
    rec = pda_copy_user([p->account UTF8String]);
    ok = rec != NULL && pda_set_password(rec, pw) == 0 && pda_write_user(rec) == 0;
    pda_unlock();
    if (rec)
        CFRelease(rec);
    if (!ok)
        return NO;
    fd = open(SETUP_DONE, O_WRONLY | O_CREAT, 0644);
    if (fd < 0)
        return NO;
    close(fd);
    return YES;
}

// the startup account goes straight to its session, at the first screen of a boot only
- (void)autoLogin
{
    NSString *name = [NSDictionary dictionaryWithContentsOfFile:AUTOLOGIN_PREFS][@"autoLoginUser"];
    int fd;

    if (name == nil)
        return;
    for (NSUInteger i = 0; i < [_view->_people count]; i++) {
        Person *p = _view->_people[i];

        if (![p->account isEqualToString:name])
            continue;
        if (access(SETUP_DONE, F_OK) != 0 && ![self presetSetupFor:p]) {
            _view->_current = i;
            [_view loadLook];
            [self setupPrompt:1 hint:NSLocalizedString(@"Choose a password for this account.", @"") bad:NO];
            return;
        }
        fd = open(AUTOLOGIN_DONE, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0)
            return;
        close(fd);
        _view->_current = i;
        [self rememberPerson:p];
        [self finishLogin:p];
        return;
    }
}

@end

// a crash prints where it happened, the session log otherwise only sees loginwindow vanish
static void crashed(int sig, siginfo_t *info, void *context)
{
    void *frames[48];
    int count = backtrace(frames, 48);

    ucontext_t *uc = context;
#if defined(__arm64__)
    void *pc = (void *)uc->uc_mcontext->__ss.__pc;
#else
    void *pc = (void *)uc->uc_mcontext->__ss.__rip;
#endif
    Dl_info at;

    fprintf(stderr, "loginwindow: signal %d at %p\n", sig, info->si_addr);
    // the faulting instruction first, the backtrace below may not survive a corrupted stack
    if (dladdr(pc, &at) && at.dli_sname != NULL)
        fprintf(stderr, "  pc %s + %ld (%s)\n", at.dli_sname, (long)((char *)pc - (char *)at.dli_saddr), at.dli_fname);
    else
        fprintf(stderr, "  pc %p\n", pc);
    // callers from the saved frame pointers
#if defined(__arm64__)
    void **fp = (void **)uc->uc_mcontext->__ss.__fp;
#else
    void **fp = (void **)uc->uc_mcontext->__ss.__rbp;
#endif

    for (int i = 0; i < 16 && fp != NULL && ((uintptr_t)fp & 7) == 0; i++) {
        void *ret = fp[1];

        if (dladdr(ret, &at) && at.dli_sname != NULL)
            fprintf(stderr, "  fp%-2d %s + %ld\n", i, at.dli_sname, (long)((char *)ret - (char *)at.dli_saddr));
        else
            fprintf(stderr, "  fp%-2d %p\n", i, ret);
        if ((void **)fp[0] <= fp)
            break;
        fp = (void **)fp[0];
    }
    fflush(stderr);
    for (int i = 0; i < count; i++) {
        Dl_info where;

        if (dladdr(frames[i], &where) && where.dli_sname != NULL)
            fprintf(stderr, "  %2d %s + %ld (%s)\n", i, where.dli_sname, (long)((char *)frames[i] - (char *)where.dli_saddr),
                    where.dli_fname ? where.dli_fname : "?");
        else
            fprintf(stderr, "  %2d %p\n", i, frames[i]);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}


int main(int argc, const char *argv[])
{
    struct sigaction action = { 0 };
    stack_t altstack = { .ss_sp = malloc(1 << 16), .ss_size = 1 << 16 };

    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSApplication *app = [NSApplication sharedApplication];
    LoginController *controller = [[LoginController alloc] init];

    sigaltstack(&altstack, NULL);
    action.sa_sigaction = crashed;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, NULL);
    sigaction(SIGBUS, &action, NULL);
    sigaction(SIGABRT, &action, NULL);
    sigaction(SIGILL, &action, NULL);
    sigaction(SIGTRAP, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    [app setDelegate:controller];
    [app run];
    [controller release];
    [pool release];
    return 0;
}
