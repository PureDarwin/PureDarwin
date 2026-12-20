// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <string.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include "common.h"

// values here are the ones measured on a Mac by calling the framework from a probe, see pd-jrs-observed-macos15.txt
static int has(CFDictionaryRef d, const char *key, const char *value)
{
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFStringRef v = CFDictionaryGetValue(d, k);
    char b[100] = "";
    if (v && CFGetTypeID(v) == CFStringGetTypeID())
        CFStringGetCString(v, b, sizeof b, kCFStringEncodingUTF8);
    return strcmp(b, value) == 0;
}

int main(void)
{
    void *h = dlopen("/System/Library/Frameworks/JavaRuntimeSupport.framework/JavaRuntimeSupport", RTLD_NOW);
    void *(*create)(int) = h ? dlsym(h, "JRSUIControlCreate") : NULL;
    void (*widget)(void *, int) = h ? dlsym(h, "JRSUIControlSetWidget") : NULL;
    void (*state)(void *, int) = h ? dlsym(h, "JRSUIControlSetState") : NULL;
    void (*dir)(void *, int) = h ? dlsym(h, "JRSUIControlSetDirection") : NULL;
    CFStringRef (*key)(int) = h ? dlsym(h, "JRSUIGetKey") : NULL;
    int (*hints)(int, int) = h ? dlsym(h, "JRSFontGetRenderingStyleForHints") : NULL;
    int (*frac)(int) = h ? dlsym(h, "JRSFontStyleUsesFractionalMetrics") : NULL;
    int (*align)(int) = h ? dlsym(h, "JRSFontAlignStyleForFractionalMeasurement") : NULL;
    CHECK(create && widget && state && dir && key && hints && frac && align, "JavaRuntimeSupport exports");
    CFMutableDictionaryRef c = create(0);
    widget(c, 5);
    state(c, 3);
    dir(c, 6);
    CHECK(has(c, "widget", "checkbox") && has(c, "state", "disabled") && has(c, "direction", "up"), "setters store the measured strings");
    widget(c, 72);
    CHECK(has(c, "widget", "checkbox"), "an unknown constant changes nothing");
    char k[100];
    CFStringGetCString(key(1), k, sizeof k, kCFStringEncodingUTF8);
    CHECK(!strcmp(k, "widget") && key(0) == NULL && key(32) == NULL, "key table");
    CHECK(hints(2, 0) == 7 && hints(0, 0) == 3 && hints(1, 1) == 0, "rendering style for hints");
    CHECK(frac(4) == 1 && frac(3) == 0 && frac(8) == 0 && align(5) == 7 && align(9) == 11, "fractional metrics and alignment");
    DONE("JavaRuntimeSupport");
}
