// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// pmset -g batt: the power sources, printed the way macOS's pmset prints them, from IOKit's power sources API
// the rest of pmset (settings, schedules, assertions) needs powerd, which PureDarwin does not have

#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

CFTypeRef IOPSCopyPowerSourcesInfo(void);
CFArrayRef IOPSCopyPowerSourcesList(CFTypeRef blob);
CFDictionaryRef IOPSGetPowerSourceDescription(CFTypeRef blob, CFTypeRef ps);
CFStringRef IOPSGetProvidingPowerSourceType(CFTypeRef snapshot);

static void str(CFDictionaryRef d, CFStringRef key, char *buf, size_t len)
{
    CFTypeRef v = CFDictionaryGetValue(d, key);
    buf[0] = 0;
    if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID())
        CFStringGetCString(v, buf, (CFIndex)len, kCFStringEncodingUTF8);
}

static int num(CFDictionaryRef d, CFStringRef key, int fallback)
{
    CFTypeRef v = CFDictionaryGetValue(d, key);
    int n;
    if (v == NULL || CFGetTypeID(v) != CFNumberGetTypeID() || !CFNumberGetValue(v, kCFNumberIntType, &n))
        return fallback;
    return n;
}

static int yes(CFDictionaryRef d, CFStringRef key)
{
    return CFDictionaryGetValue(d, key) == kCFBooleanTrue;
}

static int batt(void)
{
    CFTypeRef blob = IOPSCopyPowerSourcesInfo();
    CFArrayRef list = IOPSCopyPowerSourcesList(blob);
    char buf[128];

    CFStringGetCString(IOPSGetProvidingPowerSourceType(blob), buf, sizeof(buf), kCFStringEncodingUTF8);
    printf("Now drawing from '%s'\n", buf);
    for (CFIndex i = 0; list != NULL && i < CFArrayGetCount(list); i++) {
        CFDictionaryRef d = IOPSGetPowerSourceDescription(blob, CFArrayGetValueAtIndex(list, i));
        char name[64], state[32];
        if (d == NULL)
            continue;
        str(d, CFSTR("Name"), name, sizeof(name));
        str(d, CFSTR("Power Source State"), state, sizeof(state));
        int percent = num(d, CFSTR("Current Capacity"), 0);
        int ac = strcmp(state, "AC Power") == 0;
        int charging = yes(d, CFSTR("Is Charging")), charged = yes(d, CFSTR("Is Charged"));
        int minutes = charging ? num(d, CFSTR("Time to Full Charge"), -1) : num(d, CFSTR("Time to Empty"), -1);

        printf(" -%s (id=%d)\t%d%%; ", name, num(d, CFSTR("Power Source ID"), 0), percent);
        if (charged)
            printf("charged; ");
        else if (charging)
            printf("charging; ");
        else if (ac)
            printf("AC attached; not charging; ");
        else
            printf("discharging; ");
        if (charged || (ac && !charging))
            printf("0:00 remaining");
        else if (minutes < 0)
            printf("(no estimate)");
        else
            printf("%d:%02d remaining", minutes / 60, minutes % 60);
        printf(" present: %s\n", yes(d, CFSTR("Is Present")) ? "true" : "false");
    }
    if (list != NULL)
        CFRelease(list);
    CFRelease(blob);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "-g") == 0 && (strcmp(argv[2], "batt") == 0 || strcmp(argv[2], "ps") == 0))
        return batt();
    fprintf(stderr, "usage: pmset -g batt\n"
                    "PureDarwin's pmset reports the power sources only, there is no powerd for settings yet\n");
    return 1;
}
