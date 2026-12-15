// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// scutil --get ComputerName | LocalHostName | HostName, read from the system configuration preferences
// the way scutil(8) on macOS reports them. the rest of scutil (the dynamic store prompt, --dns, --nwi,
// --set) is not here yet

#include "plistcommon.h"

#include <stdlib.h>
#include <string.h>

#define PREFS "/Library/Preferences/SystemConfiguration/preferences.plist"

static CFTypeRef path_get(CFTypeRef root, const char *const *keys)
{
    CFTypeRef cur = root;

    for (; *keys != NULL && cur != NULL; keys++) {
        CFStringRef k;
        if (CFGetTypeID(cur) != CFDictionaryGetTypeID())
            return NULL;
        k = pl_cfstr(*keys);
        cur = CFDictionaryGetValue(cur, k);
        CFRelease(k);
    }
    return cur;
}

static void usage(void)
{
    fputs("usage: scutil --get pref\n"
          "\tpref\tComputerName, LocalHostName or HostName\n", stderr);
    exit(1);
}

int main(int argc, char **argv)
{
    static const char *const computer[] = { "System", "System", "ComputerName", NULL };
    static const char *const local[] = { "System", "Network", "HostNames", "LocalHostName", NULL };
    static const char *const host[] = { "System", "System", "HostName", NULL };
    const char *const *keys;
    CFPropertyListRef prefs;
    CFTypeRef v;
    char *s;

    if (argc != 3 || strcmp(argv[1], "--get") != 0)
        usage();
    if (!strcmp(argv[2], "ComputerName"))
        keys = computer;
    else if (!strcmp(argv[2], "LocalHostName"))
        keys = local;
    else if (!strcmp(argv[2], "HostName"))
        keys = host;
    else
        usage();
    prefs = pl_load(PREFS, NULL, NULL);
    v = prefs != NULL ? path_get(prefs, keys) : NULL;
    if (v == NULL || CFGetTypeID(v) != CFStringGetTypeID()) {
        printf("%s: not set\n", argv[2]);
        return 1;
    }
    s = pl_cstr(v);
    puts(s);
    free(s);
    return 0;
}
