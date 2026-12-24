// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// types_test.m - compares the type encodings of our AppKit, Foundation, CoreData and QuartzCore methods with the documented types
// An int where an app expects an NSInteger hands it 4294967295 for -1, a double where it expects a float hands it noise
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include "doctypes.h"

static char code(const char *t) {
    while (*t && strchr("rnNoORVA", *t)) t++;
    if (*t == 'l') return 'q';
    if (*t == 'L') return 'Q';
    return *t == 'B' || *t == 'C' ? 'c' : *t;
}

int main(void) {
    int bad = 0, checked = 0, absent = 0;
    const char *extra[] = { "AppKit", "CoreData", "QuartzCore", "CoreImage" };
    for (int i = 0; i < 4; i++) {
        char path[128];
        snprintf(path, sizeof(path), "/System/Library/Frameworks/%s.framework/%s", extra[i], extra[i]);
        if (!dlopen(path, RTLD_LAZY)) printf("FAIL cannot load %s\n", path), bad++;
    }
    for (size_t i = 0; i < sizeof(documented) / sizeof(documented[0]); i++) {
        const char *sel = documented[i].sel, *types = documented[i].types;
        Class cls = objc_getClass(documented[i].cls);
        SEL name = sel_registerName(sel + 1);
        Method m = !cls ? NULL : *sel == '+' ? class_getClassMethod(cls, name) : class_getInstanceMethod(cls, name);
        if (!m) { absent++; continue; }
        if (method_getNumberOfArguments(m) != strlen(types) + 1) continue;
        checked++;
        for (unsigned a = 0; types[a]; a++) {
            char *t = a ? method_copyArgumentType(m, a + 1) : method_copyReturnType(m);
            char have = code(t), want = code(&types[a]);
            if (types[a] != '.' && have != want) {
                bad++;
                printf("FAIL %s %s slot %u is %s, documented as %c\n", documented[i].cls, sel, a, t, types[a]);
            }
            free(t);
        }
    }
    printf("types_test: %d methods checked, %d not there, %d wrong\n", checked, absent, bad);
    return bad != 0;
}
