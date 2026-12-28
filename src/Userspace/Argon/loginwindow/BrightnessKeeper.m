// BrightnessKeeper.m - keeps the built-in screen's level over a restart
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import "BrightnessKeeper.h"
#include "pdpanel.h"
#include <fcntl.h>
#include <unistd.h>

#define LEVEL_PREFS @"/Library/Preferences/org.puredarwin.brightness.plist"
// once a boot, launchd empties /var/run
#define LEVEL_SET "/var/run/org.puredarwin.brightness.set"

static int saved = -1;
static unsigned changes;

static void save(void)
{
    struct pdpanel p;

    if (pdpanel_open(&p) == 0 && p.level_service != IO_OBJECT_NULL && p.percent != saved &&
        [@{ @"Level": @(p.percent) } writeToFile:LEVEL_PREFS atomically:YES])
        saved = p.percent;
    pdpanel_close(&p);
}

static void changed(void *unused)
{
    struct pdpanel p;
    unsigned mine = ++changes;

    if (saved < 0) {
        BOOL there = pdpanel_open(&p) == 0 && p.level_service != IO_OBJECT_NULL;
        id level = there ? [NSDictionary dictionaryWithContentsOfFile:LEVEL_PREFS][@"Level"] : nil;
        int fd = there ? open(LEVEL_SET, O_WRONLY | O_CREAT | O_EXCL, 0644) : -1;

        // at the first sight of the panel in a boot
        if (fd >= 0) {
            close(fd);
            if ([level isKindOfClass:[NSNumber class]] && [level intValue] >= 0 && [level intValue] <= 100)
                pdpanel_set_percent(&p, [level intValue]);
        }
        if (there)
            saved = p.percent;
        pdpanel_close(&p);
        if (level != nil || !there)
            return;
    }
    // written once the level has rested for two seconds
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        if (mine == changes)
            save();
    });
}

void keepBrightness(void)
{
    pdpanel_watch(changed, NULL);
}
