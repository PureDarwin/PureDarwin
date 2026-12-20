// BatteryMenu.m - the battery extra: charge, state, time remaining and the power source
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// the values come from IOKit's power sources API, the same one pmset -g batt reads.
// IOKit's change notification is registered, but nothing on PureDarwin posts it yet,
// so a slow timer reads the sources once a minute as well

#import "BatteryMenu.h"
#import "MenuBarView.h"

// IOKit's power sources API, declared here as pmset does
typedef void (*BatteryPSCallback)(void *context);
CFTypeRef IOPSCopyPowerSourcesInfo(void);
CFArrayRef IOPSCopyPowerSourcesList(CFTypeRef blob);
CFDictionaryRef IOPSGetPowerSourceDescription(CFTypeRef blob, CFTypeRef ps);
CFRunLoopSourceRef IOPSNotificationCreateRunLoopSource(BatteryPSCallback callback, void *context);

NSString *const BatteryChangedNotification = @"BatteryChangedNotification";
static NSString *const ShowPercentKey = @"PDBatteryShowPercentage";

#define GlyphW 25
#define GlyphH 12

@interface BatteryMenu () {
    BOOL _present, _onAC, _charging, _charged;
    int _percent, _minutes;
    CFRunLoopSourceRef _source;
    NSTimer *_timer;
}
- (void)refresh;
@end

static void powerSourcesChanged(void *context)
{
    [(BatteryMenu *)context refresh];
}

static int dictInt(CFDictionaryRef d, CFStringRef key, int fallback)
{
    CFTypeRef v = CFDictionaryGetValue(d, key);
    int n;

    if (v == NULL || CFGetTypeID(v) != CFNumberGetTypeID() || !CFNumberGetValue(v, kCFNumberIntType, &n))
        return fallback;
    return n;
}

static BOOL dictYes(CFDictionaryRef d, CFStringRef key)
{
    return CFDictionaryGetValue(d, key) == kCFBooleanTrue;
}

@implementation BatteryMenu

+ (BatteryMenu *)shared
{
    static BatteryMenu *shared;

    if (shared == nil) {
        shared = [[BatteryMenu alloc] init];
        [shared refresh];
    }
    return shared;
}

- (id)init
{
    self = [super init];
    _minutes = -1;
    _source = IOPSNotificationCreateRunLoopSource(powerSourcesChanged, self);
    if (_source != NULL)
        CFRunLoopAddSource(CFRunLoopGetMain(), _source, kCFRunLoopCommonModes);
    // the fallback, slow on purpose, the notification covers changes once something posts it
    _timer = [[NSTimer scheduledTimerWithTimeInterval:60 target:self selector:@selector(tick:) userInfo:nil repeats:YES] retain];
    return self;
}

- (void)tick:(NSTimer *)timer
{
    [self refresh];
}

// the first present internal battery is the one shown, as on a laptop with one pack
- (void)refresh
{
    CFTypeRef blob = IOPSCopyPowerSourcesInfo();
    CFArrayRef list = blob != NULL ? IOPSCopyPowerSourcesList(blob) : NULL;
    BOOL present = NO, onAC = YES, charging = NO, charged = NO;
    int percent = 0, minutes = -1;

    for (CFIndex i = 0; list != NULL && i < CFArrayGetCount(list); i++) {
        CFDictionaryRef d = IOPSGetPowerSourceDescription(blob, CFArrayGetValueAtIndex(list, i));
        CFTypeRef state;

        if (d == NULL || !dictYes(d, CFSTR("Is Present")))
            continue;
        present = YES;
        state = CFDictionaryGetValue(d, CFSTR("Power Source State"));
        onAC = state == NULL || CFGetTypeID(state) != CFStringGetTypeID() || CFEqual(state, CFSTR("AC Power"));
        charging = dictYes(d, CFSTR("Is Charging"));
        charged = dictYes(d, CFSTR("Is Charged"));
        percent = dictInt(d, CFSTR("Current Capacity"), 0);
        minutes = charging ? dictInt(d, CFSTR("Time to Full Charge"), -1) : dictInt(d, CFSTR("Time to Empty"), -1);
        break;
    }
    if (list != NULL)
        CFRelease(list);
    if (blob != NULL)
        CFRelease(blob);
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;

    if (present == _present && onAC == _onAC && charging == _charging && charged == _charged && percent == _percent && minutes == _minutes)
        return;
    _present = present;
    _onAC = onAC;
    _charging = charging;
    _charged = charged;
    _percent = percent;
    _minutes = minutes;
    [[NSNotificationCenter defaultCenter] postNotificationName:BatteryChangedNotification object:nil];
}

- (BOOL)present
{
    return _present;
}

- (BOOL)showsPercent
{
    return [[NSUserDefaults standardUserDefaults] boolForKey:ShowPercentKey];
}

- (NSString *)percentText
{
    return [NSString stringWithFormat:@"%d%%", _percent];
}

- (CGFloat)contentWidthWithFont:(NSFont *)font
{
    CGFloat w = GlyphW;

    if ([self showsPercent])
        w += 4 + ceil([[self percentText] sizeWithAttributes:@{ NSFontAttributeName: font }].width);
    return w;
}

// a lightning bolt centred in r
static NSBezierPath *boltPath(NSRect r)
{
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat x = NSMinX(r), y = NSMinY(r), w = NSWidth(r), h = NSHeight(r);

    [p moveToPoint:NSMakePoint(x + w * 0.62, y + h)];
    [p lineToPoint:NSMakePoint(x + w * 0.18, y + h * 0.44)];
    [p lineToPoint:NSMakePoint(x + w * 0.48, y + h * 0.44)];
    [p lineToPoint:NSMakePoint(x + w * 0.36, y)];
    [p lineToPoint:NSMakePoint(x + w * 0.82, y + h * 0.58)];
    [p lineToPoint:NSMakePoint(x + w * 0.52, y + h * 0.58)];
    [p closePath];
    return p;
}

// a two pin plug centred in r, the cord leaving at the bottom
static NSBezierPath *plugPath(NSRect r)
{
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat x = NSMinX(r), y = NSMinY(r), w = NSWidth(r), h = NSHeight(r);

    [p appendBezierPathWithRect:NSMakeRect(x + w * 0.30, y + h * 0.72, w * 0.10, h * 0.28)];
    [p appendBezierPathWithRect:NSMakeRect(x + w * 0.60, y + h * 0.72, w * 0.10, h * 0.28)];
    [p appendBezierPathWithRoundedRect:NSMakeRect(x + w * 0.20, y + h * 0.30, w * 0.60, h * 0.44) xRadius:w * 0.12 yRadius:w * 0.12];
    [p appendBezierPathWithRect:NSMakeRect(x + w * 0.44, y, w * 0.12, h * 0.32)];
    return p;
}

- (void)drawInRect:(NSRect)rect ink:(NSColor *)ink font:(NSFont *)font
{
    NSRect body = NSMakeRect(NSMinX(rect) + 0.5, floor(NSMidY(rect) - GlyphH / 2) + 0.5, GlyphW - 3, GlyphH - 1);
    NSBezierPath *outline = [NSBezierPath bezierPathWithRoundedRect:body xRadius:2.5 yRadius:2.5];
    NSRect inner = NSInsetRect(body, 2, 2);
    NSColor *fill = _percent < 10 && !_onAC ? [NSColor colorWithCalibratedRed:0.90 green:0.20 blue:0.17 alpha:1] : ink;
    BOOL plug = _onAC && !_charging;

    [[ink colorWithAlphaComponent:0.55] setStroke];
    [outline setLineWidth:1];
    [outline stroke];
    // the terminal nub on the right
    [[ink colorWithAlphaComponent:0.55] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMaxX(body) + 1, NSMidY(body) - 2, 1.5, 4) xRadius:0.75 yRadius:0.75] fill];

    inner.size.width = floor(NSWidth(inner) * _percent / 100.0 + 0.5);
    if (_percent > 0 && NSWidth(inner) < 1)
        inner.size.width = 1;
    if (NSWidth(inner) > 0) {
        [fill setFill];
        [[NSBezierPath bezierPathWithRoundedRect:inner xRadius:1 yRadius:1] fill];
    }

    if (_charging || plug) {
        NSRect mark = NSInsetRect(body, (NSWidth(body) - 9) / 2, 0.5);
        NSBezierPath *p = _charging ? boltPath(mark) : plugPath(NSInsetRect(mark, 1, 0.5));
        // a halo in the bar's own colour keeps the mark legible over the fill
        NSColor *bar = [[ink colorUsingColorSpaceName:NSCalibratedRGBColorSpace] brightnessComponent] > 0.5 ? [NSColor blackColor] : [NSColor whiteColor];
        [bar setStroke];
        [p setLineWidth:1.5];
        [p stroke];
        [ink setFill];
        [p fill];
    }

    if ([self showsPercent]) {
        NSDictionary *attrs = @{ NSFontAttributeName: font, NSForegroundColorAttributeName: ink };
        NSString *text = [self percentText];
        NSSize size = [text sizeWithAttributes:attrs];
        [text drawAtPoint:NSMakePoint(NSMinX(rect) + GlyphW + 4, floor(NSMidY(rect) - size.height / 2)) withAttributes:attrs];
    }
}

- (NSString *)stateText
{
    if (_charged)
        return NSLocalizedString(@"Fully Charged", @"battery menu, state");
    if (_charging)
        return NSLocalizedString(@"Charging", @"battery menu, state");
    if (_onAC)
        return NSLocalizedString(@"Not Charging", @"battery menu, state");
    return NSLocalizedString(@"Discharging", @"battery menu, state");
}

// nil when no estimate applies, plugged in and not charging say
- (NSString *)timeText
{
    if (_charged || (_onAC && !_charging))
        return nil;
    if (_minutes < 0)
        return NSLocalizedString(@"Calculating...", @"battery menu, no time estimate yet");
    NSString *hm = [NSString stringWithFormat:@"%d:%02d", _minutes / 60, _minutes % 60];
    if (_charging)
        return [NSString stringWithFormat:NSLocalizedString(@"%@ until full", @"battery menu, time to full charge"), hm];
    return [NSString stringWithFormat:NSLocalizedString(@"%@ remaining", @"battery menu, time to empty"), hm];
}

static void addInfo(NSMenu *menu, NSString *title)
{
    NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:title action:NULL keyEquivalent:@""] autorelease];
    [item setEnabled:NO];
    [menu addItem:item];
}

- (NSMenu *)menu
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@"Battery"] autorelease];
    NSMenuItem *item;
    NSString *time;

    [self refresh];
    [menu setAutoenablesItems:NO];
    addInfo(menu, [self percentText]);
    addInfo(menu, [self stateText]);
    if ((time = [self timeText]) != nil)
        addInfo(menu, time);
    addInfo(menu, _onAC ? NSLocalizedString(@"Power Source: Power Adapter", @"battery menu") : NSLocalizedString(@"Power Source: Battery", @"battery menu"));
    [menu addItem:[NSMenuItem separatorItem]];
    item = [menu addItemWithTitle:NSLocalizedString(@"Show Percentage in Menu Bar", @"battery menu, toggle") action:@selector(togglePercent:) keyEquivalent:@""];
    [item setTarget:self];
    [item setState:[self showsPercent] ? NSOnState : NSOffState];
    item = [menu addItemWithTitle:NSLocalizedString(@"Battery Settings...", @"battery menu, opens Settings on the Power pane") action:@selector(openSettings:) keyEquivalent:@""];
    [item setTarget:self];
    return menu;
}

- (void)togglePercent:(id)sender
{
    NSUserDefaults *defaults = [NSUserDefaults standardUserDefaults];

    [defaults setBool:![self showsPercent] forKey:ShowPercentKey];
    [defaults synchronize];
    [[NSNotificationCenter defaultCenter] postNotificationName:BatteryChangedNotification object:nil];
}

- (void)openSettings:(id)sender
{
    // Settings opens on the pane named here, its Power pane holds the battery
    CFPreferencesSetAppValue(CFSTR("OpenPane"), CFSTR("power"), CFSTR("org.puredarwin.Settings"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
    [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Settings.app"];
}

@end
