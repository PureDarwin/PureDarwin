// PDAccessibilityState.h - a person's accessibility choices as the one number the compositor reads
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Settings sends it after a change and the menu bar at login. libswc's accessibility.h describes the number, 0 in a
// field stands for the usual value

#include <math.h>

#define PDAccessibilityStateName "org.puredarwin.WindowServer.accessibility"

static double PDAccessibilityValue(CFStringRef key, CFStringRef domain)
{
    id value = [(id)CFPreferencesCopyAppValue(key, domain) autorelease];

    return [value respondsToSelector:@selector(doubleValue)] ? [value doubleValue] : 0;
}

static uint64_t PDAccessibilityState(void)
{
    static const struct { CFStringRef key; uint64_t flags; } keys[] = {
        { CFSTR("closeViewHotkeysEnabled"), 0x1 }, { CFSTR("reduceMotion"), 0x2 }, { CFSTR("reduceTransparency"), 0x4 },
        // contrast makes everything solid too
        { CFSTR("increaseContrast"), 0x4 | 0x8 }, { CFSTR("stickyKey"), 0x10 }, { CFSTR("slowKey"), 0x20 },
    };
    CFStringRef domain = CFSTR("com.apple.universalaccess");
    double size = PDAccessibilityValue(CFSTR("mouseDriverCursorSize"), domain), hold = PDAccessibilityValue(CFSTR("slowKeyDelay"), domain);
    // both count in steps of 15 ms
    double repeat = 15 * PDAccessibilityValue(CFSTR("KeyRepeat"), kCFPreferencesAnyApplication);
    double wait = 15 * PDAccessibilityValue(CFSTR("InitialKeyRepeat"), kCFPreferencesAnyApplication);
    uint64_t state = 0;

    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (PDAccessibilityValue(keys[i].key, domain) != 0)
            state |= keys[i].flags;
    }
    if ((int)PDAccessibilityValue(CFSTR("AppleKeyboardUIMode"), kCFPreferencesAnyApplication) & 2)
        state |= 0x40;
    if (size > 1)
        state |= (uint64_t)lround(MIN(size, 4) * 10) << 8;
    if (hold > 0)
        state |= (uint64_t)lround(MIN(MAX(hold / 10, 1), 255)) << 16;
    // slower than one in two seconds is the way to say never
    if (repeat > 0)
        state |= (repeat > 2000 ? 255 : (uint64_t)lround(MIN(MAX(1000 / repeat, 1), 254))) << 24;
    if (wait > 0)
        state |= (uint64_t)lround(MIN(wait, 65535)) << 32;
    return state;
}
