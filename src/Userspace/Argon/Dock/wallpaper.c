/*
 * wallpaper.c - shows and sets the desktop picture from a shell, for scripts and tests.
 *
 * Writes the same org.puredarwin.Dock keys Settings does (see PDDesktopPicture.h) for the
 * user running it, then posts org.puredarwin.Dock.prefs so the desktop redraws at once.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

uint32_t notify_post(const char *name);

#define DOCK_DOMAIN CFSTR("org.puredarwin.Dock")
#define PICTURES "/System/Library/Desktop Pictures"

static const char *modes[] = { "fill", "fit", "stretch", "center", "tile" };

static void usage(void)
{
    fprintf(stderr,
        "usage: wallpaper                      show the current settings\n"
        "       wallpaper list                 list the bundled pictures\n"
        "       wallpaper set NAME|FILE        a bundled picture by name, or any image file\n"
        "       wallpaper none                 the solid colour alone\n"
        "       wallpaper mode fill|fit|stretch|center|tile\n"
        "       wallpaper color '#RRGGBB'      the colour around and behind the picture\n"
        "       wallpaper reset                back to the default picture, mode and colour\n");
    exit(2);
}

static void put(CFStringRef key, const char *value)
{
    CFStringRef v = value != NULL ? CFStringCreateWithCString(NULL, value, kCFStringEncodingUTF8) : NULL;

    CFPreferencesSetAppValue(key, v, DOCK_DOMAIN);
    if (v != NULL)
        CFRelease(v);
}

static void show(CFStringRef key, const char *label, const char *fallback)
{
    CFPropertyListRef v = CFPreferencesCopyAppValue(key, DOCK_DOMAIN);
    char buf[PATH_MAX];

    if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID() && CFStringGetCString(v, buf, sizeof(buf), kCFStringEncodingUTF8))
        printf("%s: %s\n", label, buf);
    else
        printf("%s: %s (default)\n", label, fallback);
    if (v != NULL)
        CFRelease(v);
}

static int list(void)
{
    DIR *d = opendir(PICTURES);
    struct dirent *e;

    if (d == NULL) {
        perror(PICTURES);
        return 1;
    }
    while ((e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);

        if (e->d_name[0] != '.' && n > 4 && strcmp(e->d_name + n - 4, ".jpg") == 0)
            printf("%.*s\n", (int)(n - 4), e->d_name);
    }
    closedir(d);
    return 0;
}

static int valid_color(const char *c)
{
    if (*c == '#')
        c++;
    if (strlen(c) != 6)
        return 0;
    for (int i = 0; i < 6; i++) {
        if (strchr("0123456789abcdefABCDEF", c[i]) == NULL)
            return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "show";
    char path[PATH_MAX], color[8];
    struct stat st;

    if (strcmp(cmd, "show") == 0 || strcmp(cmd, "get") == 0) {
        show(CFSTR("DesktopPicture"), "picture", "Sunset");
        show(CFSTR("DesktopPictureMode"), "mode", "fill");
        show(CFSTR("DesktopColor"), "color", "#D97859");
        return 0;
    }
    if (strcmp(cmd, "list") == 0)
        return list();
    if (strcmp(cmd, "set") == 0 && argc == 3) {
        const char *arg = argv[2];

        // a file the shell can see is stored as its full path, anything else must be a bundled name
        if (strchr(arg, '/') != NULL || stat(arg, &st) == 0) {
            if (realpath(arg, path) == NULL || stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
                fprintf(stderr, "wallpaper: %s: no such file\n", arg);
                return 1;
            }
            put(CFSTR("DesktopPicture"), path);
        } else {
            snprintf(path, sizeof(path), "%s/%s.jpg", PICTURES, arg);
            if (stat(path, &st) != 0) {
                fprintf(stderr, "wallpaper: no bundled picture named %s, see wallpaper list\n", arg);
                return 1;
            }
            put(CFSTR("DesktopPicture"), arg);
        }
    } else if (strcmp(cmd, "none") == 0 && argc == 2) {
        put(CFSTR("DesktopPicture"), "None");
    } else if (strcmp(cmd, "mode") == 0 && argc == 3) {
        int found = 0;

        for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
            found |= strcasecmp(argv[2], modes[i]) == 0;
        if (!found)
            usage();
        for (char *c = argv[2]; *c; c++)
            *c = (char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
        put(CFSTR("DesktopPictureMode"), argv[2]);
    } else if ((strcmp(cmd, "color") == 0 || strcmp(cmd, "colour") == 0) && argc == 3) {
        if (!valid_color(argv[2])) {
            fprintf(stderr, "wallpaper: colour must be #RRGGBB\n");
            return 1;
        }
        snprintf(color, sizeof(color), "#%s", argv[2][0] == '#' ? argv[2] + 1 : argv[2]);
        put(CFSTR("DesktopColor"), color);
    } else if (strcmp(cmd, "reset") == 0 && argc == 2) {
        put(CFSTR("DesktopPicture"), NULL);
        put(CFSTR("DesktopPictureMode"), NULL);
        put(CFSTR("DesktopColor"), NULL);
    } else {
        usage();
    }
    if (!CFPreferencesAppSynchronize(DOCK_DOMAIN)) {
        fprintf(stderr, "wallpaper: could not save the preferences\n");
        return 1;
    }
    notify_post("org.puredarwin.Dock.prefs");
    return 0;
}
