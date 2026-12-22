// open.c - open files, folders, URLs and apps through LaunchServices
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreServices/CoreServices.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
extern char **_LSSessionEnvironment(void);

static CFURLRef fileURL(const char *path, Boolean dir)
{
    return CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), dir);
}

static CFStringRef cfstr(const char *s)
{
    return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

// the store layout reaches the system's files through links into /nix/store, so a real path names the store.
// Name the file by its path without the store entry when that path still reaches the same file
static void storeLogicalPath(char *path)
{
    struct stat a, b;
    const char *rest;

    if (strncmp(path, "/nix/store/", 11) != 0 || (rest = strchr(path + 11, '/')) == NULL)
        return;
    if (stat(path, &a) == 0 && stat(rest, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino)
        memmove(path, rest, strlen(rest) + 1);
}

// an app by path, by bundle name with or without .app, or by display name
static CFURLRef findApp(const char *name)
{
    char real[PATH_MAX];

    if ((strchr(name, '/') != NULL || access(name, F_OK) == 0) && realpath(name, real) != NULL) {
        storeLogicalPath(real);
        return fileURL(real, true);
    }

    CFStringRef want = cfstr(name);
    CFArrayRef apps = LSCopyAllApplicationURLs();
    CFURLRef found = NULL;

    for (CFIndex i = 0; apps && i < CFArrayGetCount(apps) && found == NULL; i++) {
        CFURLRef app = CFArrayGetValueAtIndex(apps, i);
        CFStringRef last = CFURLCopyLastPathComponent(app);
        CFStringRef display = LSCopyDisplayNameForURL(app);
        CFMutableStringRef bare = CFStringCreateMutableCopy(NULL, 0, last);

        if (CFStringHasSuffix(bare, CFSTR(".app")))
            CFStringDelete(bare, CFRangeMake(CFStringGetLength(bare) - 4, 4));
        if (CFStringCompare(last, want, kCFCompareCaseInsensitive) == 0 ||
            CFStringCompare(bare, want, kCFCompareCaseInsensitive) == 0 ||
            (display && CFStringCompare(display, want, kCFCompareCaseInsensitive) == 0))
            found = CFRetain(app);
        CFRelease(last);
        CFRelease(bare);
        if (display)
            CFRelease(display);
    }
    if (apps)
        CFRelease(apps);
    CFRelease(want);
    return found;
}

static CFURLRef itemURL(const char *arg)
{
    char real[PATH_MAX];
    const char *colon = strchr(arg, ':');

    // a scheme is letters, digits, + - . before the colon
    if (colon != NULL && colon > arg && access(arg, F_OK) != 0) {
        CFStringRef s = cfstr(arg);
        CFURLRef u = CFURLCreateWithString(NULL, s, NULL);
        CFRelease(s);
        return u;
    }
    if (realpath(arg, real) == NULL) {
        fprintf(stderr, "The file %s does not exist.\n", arg);
        return NULL;
    }
    storeLogicalPath(real);
    return fileURL(real, false);
}

// --args goes straight to the executable, LaunchServices passes only items
static int spawnWithArgs(CFURLRef app, CFArrayRef items, char **extra, int nextra, int wait)
{
    CFBundleRef b = CFBundleCreate(NULL, app);
    CFURLRef exe = b ? CFBundleCopyExecutableURL(b) : NULL;
    char path[PATH_MAX];
    char **argv;
    int n = 0, status;
    pid_t pid;

    if (exe == NULL || !CFURLGetFileSystemRepresentation(exe, true, (UInt8 *)path, sizeof(path))) {
        fprintf(stderr, "open: no executable in the app\n");
        return 1;
    }
    argv = calloc(CFArrayGetCount(items) + nextra + 2, sizeof(*argv));
    argv[n++] = path;
    for (CFIndex i = 0; i < CFArrayGetCount(items); i++) {
        char *buf = malloc(PATH_MAX);
        CFURLRef u = CFArrayGetValueAtIndex(items, i);
        if (CFURLGetFileSystemRepresentation(u, true, (UInt8 *)buf, PATH_MAX) && CFURLCopyScheme(u) &&
            CFStringCompare(CFURLCopyScheme(u), CFSTR("file"), 0) == 0)
            argv[n++] = buf;
        else if (CFStringGetCString(CFURLGetString(u), buf, PATH_MAX, kCFStringEncodingUTF8))
            argv[n++] = buf;
    }
    for (int i = 0; i < nextra; i++)
        argv[n++] = extra[i];
    if (posix_spawn(&pid, path, NULL, NULL, argv, _LSSessionEnvironment()) != 0) {
        perror("open");
        return 1;
    }
    if (wait)
        waitpid(pid, &status, 0);
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "Usage: open [-e] [-t] [-R] [-n] [-W] [-a application] [-b bundle_identifier] [filenames] [--args arguments]\n");
    return 1;
}

int main(int argc, char **argv)
{
    CFURLRef app = NULL;
    CFMutableArrayRef items = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    LSLaunchFlags flags = kLSLaunchDefaults;
    int reveal = 0, wait = 0, nextra = 0, i;
    char **extra = NULL;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--args") == 0) {
            extra = argv + i + 1;
            nextra = argc - i - 1;
            break;
        } else if (strcmp(a, "-a") == 0 && i + 1 < argc) {
            if ((app = findApp(argv[++i])) == NULL) {
                fprintf(stderr, "Unable to find application named '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(a, "-b") == 0 && i + 1 < argc) {
            CFStringRef id = cfstr(argv[++i]);
            CFArrayRef apps = LSCopyApplicationURLsForBundleIdentifier(id, NULL);
            CFRelease(id);
            if (apps == NULL || CFArrayGetCount(apps) == 0) {
                fprintf(stderr, "Unable to find application with identifier '%s'\n", argv[i]);
                return 1;
            }
            app = CFRetain(CFArrayGetValueAtIndex(apps, 0));
            CFRelease(apps);
        } else if (strcmp(a, "-e") == 0) {
            app = findApp("Text Editor");
        } else if (strcmp(a, "-t") == 0) {
            app = LSCopyDefaultApplicationURLForContentType(CFSTR("public.plain-text"), kLSRolesAll, NULL);
            if (app == NULL)
                app = findApp("Text Editor");
        } else if (strcmp(a, "-R") == 0) {
            reveal = 1;
        } else if (strcmp(a, "-n") == 0) {
            flags |= kLSLaunchNewInstance;
        } else if (strcmp(a, "-W") == 0) {
            wait = 1;
        } else if (strcmp(a, "-g") == 0 || strcmp(a, "-j") == 0 || strcmp(a, "-F") == 0) {
            ;    // background, hidden and fresh launches all look the same here
        } else if (a[0] == '-' && a[1] != 0) {
            return usage();
        } else {
            CFURLRef u = itemURL(a);
            if (u == NULL)
                return 1;
            // a folder is shown in Finder, the reveal case shows the folder holding the item
            if (reveal) {
                CFURLRef parent = CFURLCreateCopyDeletingLastPathComponent(NULL, u);
                CFRelease(u);
                u = parent;
            }
            CFArrayAppendValue(items, u);
            CFRelease(u);
        }
    }
    if (app == NULL && CFArrayGetCount(items) == 0)
        return usage();
    if (reveal && app == NULL)
        app = findApp("/System/Library/CoreServices/Finder.app");
    if (app != NULL && (nextra > 0 || wait))
        return spawnWithArgs(app, items, extra, nextra, wait);

    LSLaunchURLSpec spec = { app, CFArrayGetCount(items) ? items : NULL, NULL, flags, NULL };
    OSStatus st = LSOpenFromURLSpec(&spec, NULL);
    if (st != noErr) {
        if (st == kLSApplicationNotFoundErr && CFArrayGetCount(items) > 0) {
            CFStringRef s = CFURLGetString(CFArrayGetValueAtIndex(items, 0));
            char buf[PATH_MAX];
            CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8);
            fprintf(stderr, "No application knows how to open %s.\n", buf);
        } else {
            fprintf(stderr, "open: LaunchServices error %d\n", (int)st);
        }
        return 1;
    }
    return 0;
}
