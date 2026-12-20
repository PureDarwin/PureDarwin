// CalendarMenu.h - the month calendar that drops down from the menu bar's clock
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

// posted when the calendar opens or closes, the bar redraws the clock's highlight
extern NSString *const CalendarChangedNotification;

@interface CalendarMenu : NSObject
+ (CalendarMenu *)shared;
// opens with its right edge at x in screen points on this month, or closes when it is already open
- (void)toggleAtRight:(CGFloat)x;
- (BOOL)isOpen;
- (void)close;
@end
