// CalendarMenu.m - the month calendar under the clock: today marked, the previous and next month a click away,
// the week starting on the locale's first day
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "CalendarMenu.h"
#import "PDWiFiUI.h"
#import "MenuBarView.h"
#include <time.h>

#define Inset 5
#define Pad 8
#define HeadH 34
#define DayNamesH 22
#define CellW 32
#define CellH 28
#define Rows 6
#define MenuW (2 * Inset + 2 * Pad + 7 * CellW)
#define MenuH (2 * Inset + HeadH + DayNamesH + Rows * CellH + Pad)
#define ButtonW 24

NSString *const CalendarChangedNotification = @"CalendarChangedNotification";

static NSColor *rgb(int r, int g, int b, CGFloat a)
{
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:a];
}

static BOOL dark(void)
{
    return [[NSAppearance currentDrawingAppearance] _isDark];
}

static NSDictionary *attrs(NSString *face, CGFloat size, NSColor *colour)
{
    NSFont *f = [NSFont fontWithName:face size:size] ?: [NSFont systemFontOfSize:size];

    return @{ NSFontAttributeName: f, NSForegroundColorAttributeName: colour };
}

static void centred(NSString *text, NSDictionary *a, NSRect r)
{
    NSSize size = [text sizeWithAttributes:a];

    [text drawAtPoint:NSMakePoint(floor(NSMidX(r) - size.width / 2), floor(NSMidY(r) - size.height / 2)) withAttributes:a];
}

static int daysIn(int year, int month)
{
    static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
        return 29;
    return days[month - 1];
}

// noon on the day, so a daylight saving change never moves it to the day before
static time_t dayTime(int year, int month, int day)
{
    struct tm tm = { 0 };

    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = 12;
    tm.tm_isdst = -1;
    return mktime(&tm);
}

@interface CalendarView : NSView {
@public
    int _year, _month;
    NSInteger _hover;
}
@end

@interface CalendarMenu () {
    NSPanel *_panel;
    CalendarView *_view;
}
@end

@implementation CalendarView

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

// previous month, back to today and next month, from the left
- (NSRect)buttonRect:(int)i
{
    return NSMakeRect(MenuW - Inset - Pad - (3 - i) * ButtonW, Inset + (HeadH - ButtonW) / 2, ButtonW, ButtonW);
}

- (void)setMonthOffset:(int)offset
{
    int m = _month - 1 + offset;

    _year += m < 0 ? (m - 11) / 12 : m / 12;
    _month = (m % 12 + 12) % 12 + 1;
    [self setNeedsDisplay:YES];
}

- (void)showToday
{
    time_t now = time(NULL);
    struct tm tm;

    localtime_r(&now, &tm);
    _year = tm.tm_year + 1900;
    _month = tm.tm_mon + 1;
    [self setNeedsDisplay:YES];
}

// the locale's first day of the week, 1 Sunday to 7 Saturday as NSCalendar counts
static int firstWeekday(void)
{
    NSUInteger first = [[NSCalendar currentCalendar] firstWeekday];

    return first >= 1 && first <= 7 ? (int)first : 1;
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    NSColor *ink = dark() ? rgb(0xee, 0xee, 0xee, 1) : rgb(0x1b, 0x1b, 0x1b, 1);
    NSColor *faint = dark() ? rgb(0xee, 0xee, 0xee, 0.35) : rgb(0x1b, 0x1b, 0x1b, 0.35);
    NSColor *muted = rgb(0x8a, 0x8a, 0x8a, 1);
    NSBezierPath *frame = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, 0.5, 0.5) xRadius:8 yRadius:8];
    NSDateFormatter *format = [[[NSDateFormatter alloc] init] autorelease];
    NSArray *names;
    time_t now = time(NULL);
    struct tm today, first;
    time_t firstTime = dayTime(_year, _month, 1);
    int lead, prevDays, first7 = firstWeekday();

    [[NSColor clearColor] set];
    NSRectFillUsingOperation(b, NSCompositeCopy);
    BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];
    CGFloat edge = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast] ? 0.75 : 0.12;

    [(dark() ? rgb(44, 44, 46, solid ? 1 : 0.96) : rgb(250, 247, 245, solid ? 1 : 0.97)) setFill];
    [frame fill];
    [(dark() ? rgb(255, 255, 255, edge) : rgb(0, 0, 0, edge)) setStroke];
    [frame stroke];

    // the month and year in the locale's order and words
    [format setDateFormat:[NSDateFormatter dateFormatFromTemplate:@"MMMMyyyy" options:0 locale:[NSLocale currentLocale]] ?: @"MMMM yyyy"];
    [[format stringFromDate:[NSDate dateWithTimeIntervalSince1970:firstTime]]
        drawAtPoint:NSMakePoint(Inset + Pad, Inset + HeadH / 2 - 9) withAttributes:attrs(@"Inter-SemiBold", 14, ink)];

    for (int i = 0; i < 3; i++) {
        NSRect r = [self buttonRect:i];
        NSBezierPath *glyph = [NSBezierPath bezierPath];
        CGFloat mx = NSMidX(r), my = NSMidY(r);

        if (_hover == -2 - i) {
            [(dark() ? rgb(255, 255, 255, 0.12) : rgb(0, 0, 0, 0.08)) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 1, 1) xRadius:5 yRadius:5] fill];
        }
        [ink set];
        if (i == 1) {
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(mx - 3, my - 3, 6, 6)] fill];
            continue;
        }
        [glyph setLineWidth:1.6];
        [glyph moveToPoint:NSMakePoint(mx + (i == 0 ? 2.5 : -2.5), my - 5)];
        [glyph lineToPoint:NSMakePoint(mx + (i == 0 ? -2.5 : 2.5), my)];
        [glyph lineToPoint:NSMakePoint(mx + (i == 0 ? 2.5 : -2.5), my + 5)];
        [glyph stroke];
    }

    // the day names start on the locale's first day, two letters each as macOS shows them
    names = [[NSCalendar currentCalendar] shortWeekdaySymbols];
    for (int c = 0; c < 7 && [names count] == 7; c++) {
        NSString *name = [names objectAtIndex:(c + first7 - 1) % 7];

        if ([name length] > 2)
            name = [name substringToIndex:2];
        centred(name, attrs(@"Inter-Medium", 11, muted),
                NSMakeRect(Inset + Pad + c * CellW, Inset + HeadH, CellW, DayNamesH));
    }

    localtime_r(&now, &today);
    localtime_r(&firstTime, &first);
    // the days of the previous month that fill the first row
    lead = (first.tm_wday - (first7 - 1) + 7) % 7;
    prevDays = daysIn(_month == 1 ? _year - 1 : _year, _month == 1 ? 12 : _month - 1);
    for (int cell = 0; cell < Rows * 7; cell++) {
        int day = cell - lead + 1;
        BOOL inMonth = day >= 1 && day <= daysIn(_year, _month);
        int shown = inMonth ? day : day < 1 ? prevDays + day : day - daysIn(_year, _month);
        NSRect r = NSMakeRect(Inset + Pad + (cell % 7) * CellW, Inset + HeadH + DayNamesH + (cell / 7) * CellH, CellW, CellH);
        BOOL isToday = inMonth && day == today.tm_mday && _month == today.tm_mon + 1 && _year == today.tm_year + 1900;
        NSColor *fg = inMonth ? ink : faint;

        if (isToday) {
            CGFloat d = MIN(CellW, CellH) - 4;

            [PDSystemAccent() setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMidX(r) - d / 2, NSMidY(r) - d / 2, d, d)] fill];
            fg = [NSColor whiteColor];
        }
        centred([NSString stringWithFormat:@"%d", shown], attrs(isToday ? @"Inter-SemiBold" : @"Inter-Regular", 13, fg), r);
    }
}

- (NSInteger)hitAt:(NSPoint)p
{
    for (int i = 0; i < 3; i++)
        if (NSPointInRect(p, [self buttonRect:i]))
            return -2 - i;
    return -1;
}

- (void)mouseDown:(NSEvent *)e
{
    NSInteger hit = [self hitAt:[self convertPoint:[e locationInWindow] fromView:nil]];

    if (hit == -2)
        [self setMonthOffset:-1];
    else if (hit == -3)
        [self showToday];
    else if (hit == -4)
        [self setMonthOffset:1];
}

- (void)mouseMoved:(NSEvent *)e
{
    NSInteger hit = [self hitAt:[self convertPoint:[e locationInWindow] fromView:nil]];

    if (hit != _hover) {
        _hover = hit;
        [self setNeedsDisplay:YES];
    }
}

// Escape closes, the arrows step through the months, as in the menus
- (void)keyDown:(NSEvent *)e
{
    switch ([e keyCode]) {
    case 53:
        [[CalendarMenu shared] close];
        break;
    case 123:
        [self setMonthOffset:-1];
        break;
    case 124:
        [self setMonthOffset:1];
        break;
    default:
        [super keyDown:e];
    }
}

@end

@implementation CalendarMenu

+ (CalendarMenu *)shared
{
    static CalendarMenu *shared;

    if (shared == nil)
        shared = [[CalendarMenu alloc] init];
    return shared;
}

- (BOOL)isOpen
{
    return _panel != nil && [_panel isVisible];
}

- (void)resigned:(NSNotification *)note
{
    [self close];
}

- (void)toggleAtRight:(CGFloat)x
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if ([self isOpen]) {
        [self close];
        return;
    }
    if (_panel == nil) {
        _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, MenuW, MenuH) styleMask:NSBorderlessWindowMask
                                              backing:NSBackingStoreBuffered defer:NO];
        [_panel setLevel:NSModalPanelWindowLevel];
        [_panel setOpaque:NO];
        [_panel setBackgroundColor:[NSColor clearColor]];
        [_panel setAcceptsMouseMovedEvents:YES];
        _view = [[CalendarView alloc] initWithFrame:NSMakeRect(0, 0, MenuW, MenuH)];
        [_panel setContentView:_view];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(resigned:) name:NSWindowDidResignKeyNotification
                                                   object:_panel];
    }
    // every opening starts on this month, as on macOS
    [_view showToday];
    _view->_hover = -1;
    [_panel setFrame:NSMakeRect(MAX(NSMinX(screen) + 6, MIN(x, NSMaxX(screen) - 6) - MenuW), NSMaxY(screen) - MenuBarHeight - 2 - MenuH,
                                MenuW, MenuH) display:NO];
    [_panel makeKeyAndOrderFront:nil];
    [_panel makeFirstResponder:_view];
    [[NSNotificationCenter defaultCenter] postNotificationName:CalendarChangedNotification object:nil];
}

- (void)close
{
    [_panel orderOut:nil];
    [[NSNotificationCenter defaultCenter] postNotificationName:CalendarChangedNotification object:nil];
}

@end
