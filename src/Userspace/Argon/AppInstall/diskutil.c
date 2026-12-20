// diskutil.c - basic diskutil interface (info, eject, unmount, list) for PureDarwin
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <unistd.h>

static void xml_escape(FILE *out, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '&': fputs("&amp;", out); break;
        case '<': fputs("&lt;", out); break;
        case '>': fputs("&gt;", out); break;
        default: fputc(*s, out); break;
        }
    }
}

static bool find_mount(const char *target, struct statfs *out) {
    char resolved[PATH_MAX];
    const char *lookup = realpath(target, resolved) ? resolved : target;
    int n = getfsstat(NULL, 0, MNT_NOWAIT);
    if (n <= 0)
        return false;
    struct statfs *buf = calloc((size_t)n, sizeof(*buf));
    if (!buf)
        return false;
    int got = getfsstat(buf, (int)((size_t)n * sizeof(*buf)), MNT_NOWAIT);
    bool found = false;
    for (int i = 0; i < got; i++) {
        const char *dev = buf[i].f_mntfromname;
        const char *shortdev = strncmp(dev, "/dev/", 5) == 0 ? dev + 5 : dev;
        if (strcmp(buf[i].f_mntonname, target) == 0 ||
            strcmp(buf[i].f_mntonname, lookup) == 0 ||
            strcmp(dev, target) == 0 ||
            strcmp(shortdev, target) == 0) {
            *out = buf[i];
            found = true;
            break;
        }
    }
    free(buf);
    if (!found && statfs(lookup, out) == 0)
        found = true;
    return found;
}

static int cmd_info(int argc, char **argv) {
    bool plist = false;
    const char *target = NULL;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "-plist") == 0)
            plist = true;
        else if (argv[i][0] != '-')
            target = argv[i];
    }
    if (!target) {
        fprintf(stderr, "usage: diskutil info [-plist] device|mountpoint\n");
        return 2;
    }
    struct statfs st;
    if (!find_mount(target, &st)) {
        fprintf(stderr, "Could not find disk: %s\n", target);
        return 1;
    }
    const char *dev = st.f_mntfromname;
    const char *ident = strncmp(dev, "/dev/", 5) == 0 ? dev + 5 : dev;
    const char *volname = strrchr(st.f_mntonname, '/');
    volname = (volname && volname[1]) ? volname + 1 : st.f_mntonname;

    if (plist) {
        fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
              "<plist version=\"1.0\">\n<dict>\n", stdout);
        fputs("\t<key>DeviceIdentifier</key>\n\t<string>", stdout);
        xml_escape(stdout, ident);
        fputs("</string>\n\t<key>DeviceNode</key>\n\t<string>", stdout);
        xml_escape(stdout, dev);
        fputs("</string>\n\t<key>FilesystemType</key>\n\t<string>", stdout);
        xml_escape(stdout, st.f_fstypename);
        fputs("</string>\n\t<key>MountPoint</key>\n\t<string>", stdout);
        xml_escape(stdout, st.f_mntonname);
        fputs("</string>\n\t<key>VolumeName</key>\n\t<string>", stdout);
        xml_escape(stdout, volname);
        fputs("</string>\n</dict>\n</plist>\n", stdout);
    } else {
        printf("   Device Identifier:         %s\n", ident);
        printf("   Device Node:               %s\n", dev);
        printf("   Volume Name:               %s\n", volname);
        printf("   Mount Point:               %s\n", st.f_mntonname);
        printf("   File System Personality:   %s\n", st.f_fstypename);
    }
    return 0;
}

static int cmd_eject(int argc, char **argv, bool allow_force) {
    bool force = false;
    const char *target = NULL;
    for (int i = 0; i < argc; i++) {
        if (allow_force && strcmp(argv[i], "force") == 0)
            force = true;
        else if (strcmp(argv[i], "-force") == 0)
            force = true;
        else if (argv[i][0] != '-')
            target = argv[i];
    }
    if (!target) {
        fprintf(stderr, "usage: diskutil eject|unmount [force] device|mountpoint\n");
        return 2;
    }
    if (force)
        execl("/usr/bin/hdiutil", "hdiutil", "detach", "-force", target, (char *)NULL);
    else
        execl("/usr/bin/hdiutil", "hdiutil", "detach", target, (char *)NULL);
    perror("diskutil: hdiutil");
    return 1;
}

static int cmd_list(void) {
    int n = getfsstat(NULL, 0, MNT_NOWAIT);
    if (n <= 0)
        return 0;
    struct statfs *buf = calloc((size_t)n, sizeof(*buf));
    if (!buf)
        return 1;
    int got = getfsstat(buf, (int)((size_t)n * sizeof(*buf)), MNT_NOWAIT);
    for (int i = 0; i < got; i++)
        printf("%s (%s) on %s\n", buf[i].f_mntfromname, buf[i].f_fstypename, buf[i].f_mntonname);
    free(buf);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: diskutil <info|eject|unmount|list> ...\n");
        return 2;
    }
    if (strcmp(argv[1], "info") == 0)
        return cmd_info(argc - 2, argv + 2);
    if (strcmp(argv[1], "eject") == 0)
        return cmd_eject(argc - 2, argv + 2, false);
    if (strcmp(argv[1], "unmount") == 0 || strcmp(argv[1], "unmountDisk") == 0)
        return cmd_eject(argc - 2, argv + 2, true);
    if (strcmp(argv[1], "list") == 0)
        return cmd_list();
    fprintf(stderr, "diskutil: unsupported verb '%s'\n", argv[1]);
    return 2;
}
