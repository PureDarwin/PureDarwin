// pkgutil.c - list and forget the package receipts installer leaves
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <limits.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RECEIPTS "/var/db/receipts"

static CFDictionaryRef loadReceipt(const char *id)
{
    char path[PATH_MAX];

    snprintf(path, sizeof(path), RECEIPTS "/%s.plist", id);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), false);
    CFReadStreamRef s = CFReadStreamCreateWithFile(NULL, url);
    CFPropertyListRef p = NULL;

    CFRelease(url);
    if (s != NULL && CFReadStreamOpen(s)) {
        p = CFPropertyListCreateWithStream(NULL, s, 0, kCFPropertyListImmutable, NULL, NULL);
        CFReadStreamClose(s);
    }
    if (s)
        CFRelease(s);
    if (p != NULL && CFGetTypeID(p) != CFDictionaryGetTypeID()) {
        CFRelease(p);
        p = NULL;
    }
    return p;
}

static void printString(const char *label, CFDictionaryRef d, CFStringRef key)
{
    CFTypeRef v = CFDictionaryGetValue(d, key);
    char buf[1024] = "";

    if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID())
        CFStringGetCString(v, buf, sizeof(buf), kCFStringEncodingUTF8);
    printf("%s: %s\n", label, buf);
}

// every receipt, or with a pattern only the ids all of which it matches, and 1 when there are none
static int pkgs(const char *pattern)
{
    DIR *d;
    struct dirent *e;
    regex_t re;
    int found = 0;

    if (pattern != NULL) {
        char *whole = NULL;
        int bad = asprintf(&whole, "^(%s)$", pattern) < 0 || regcomp(&re, whole, REG_EXTENDED | REG_NOSUB) != 0;

        free(whole);
        if (bad) {
            fprintf(stderr, "pkgutil: bad regular expression '%s'\n", pattern);
            return 1;
        }
    }
    d = opendir(RECEIPTS);

    while (d != NULL && (e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l <= 6 || strcmp(e->d_name + l - 6, ".plist") != 0)
            continue;
        e->d_name[l - 6] = 0;
        if (pattern != NULL && regexec(&re, e->d_name, 0, NULL, 0) != 0)
            continue;
        puts(e->d_name);
        found = 1;
    }
    if (d)
        closedir(d);
    if (pattern != NULL)
        regfree(&re);
    return pattern != NULL && !found;
}

static int files(const char *id)
{
    char path[PATH_MAX], line[PATH_MAX];
    FILE *f;

    snprintf(path, sizeof(path), RECEIPTS "/%s.files", id);
    if ((f = fopen(path, "r")) == NULL) {
        fprintf(stderr, "No receipt for '%s' found at '/'.\n", id);
        return 1;
    }
    while (fgets(line, sizeof(line), f))
        fputs(line, stdout);
    fclose(f);
    return 0;
}

static int info(const char *id)
{
    CFDictionaryRef d = loadReceipt(id);

    if (d == NULL) {
        fprintf(stderr, "No receipt for '%s' found at '/'.\n", id);
        return 1;
    }
    printString("package-id", d, CFSTR("PackageIdentifier"));
    printString("version", d, CFSTR("PackageVersion"));
    printf("volume: /\n");
    printString("location", d, CFSTR("InstallPrefixPath"));
    CFDateRef date = CFDictionaryGetValue(d, CFSTR("InstallDate"));
    if (date != NULL && CFGetTypeID(date) == CFDateGetTypeID())
        printf("install-time: %ld\n", (long)(CFDateGetAbsoluteTime(date) + kCFAbsoluteTimeIntervalSince1970));
    CFRelease(d);
    return 0;
}

static int forget(const char *id)
{
    char path[PATH_MAX];
    int r;

    snprintf(path, sizeof(path), RECEIPTS "/%s.plist", id);
    r = unlink(path);
    snprintf(path, sizeof(path), RECEIPTS "/%s.files", id);
    unlink(path);
    if (r != 0) {
        fprintf(stderr, "No receipt for '%s' found at '/'.\n", id);
        return 1;
    }
    printf("Forgot package '%s' on '/'.\n", id);
    return 0;
}

// the signature of a xar archive (.xip or flat .pkg), checked by xip
static int checkSignature(const char *path)
{
    execl("/usr/bin/xip", "xip", "--check", path, (char *)NULL);
    perror("pkgutil: /usr/bin/xip");
    return 1;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *next = i + 1 < argc ? argv[i + 1] : NULL;

        if (strcmp(a, "--pkgs") == 0 || strcmp(a, "--packages") == 0)
            return pkgs(NULL);
        if (strncmp(a, "--pkgs=", 7) == 0)
            return pkgs(a + 7);
        if (strcmp(a, "--files") == 0 && next)
            return files(next);
        if ((strcmp(a, "--pkg-info") == 0 || strcmp(a, "--info") == 0) && next)
            return info(next);
        if (strcmp(a, "--forget") == 0 && next)
            return forget(next);
        if (strcmp(a, "--check-signature") == 0 && next)
            return checkSignature(next);
    }
    fprintf(stderr, "usage: pkgutil --pkgs[=regex] | --files id | --pkg-info id | --forget id | --check-signature path\n");
    return 1;
}
