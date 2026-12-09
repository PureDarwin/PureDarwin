// xcode-select.c - print or change the active developer directory
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "xcselect.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define LINK_PATH "/var/db/xcode_select_link"

static const char usage[] =
    "Usage: xcode-select [options]\n"
    "\n"
    "Print or change the path to the active developer directory. This directory\n"
    "controls which tools are used for the Xcode command line tools (for example, \n"
    "xcodebuild) as well as the BSD development commands (such as cc and make).\n"
    "\n"
    "Options:\n"
    "  -h, --help                  print this help message and exit\n"
    "  -p, --print-path            print the path of the active developer directory\n"
    "  -s <path>, --switch <path>  set the path for the active developer directory\n"
    "  --install                   open a dialog for installation of the command line developer tools\n"
    "  -v, --version               print the xcode-select version\n"
    "  -r, --reset                 reset to the default command line tools path\n";

static int need_root(const char *what)
{
    if (geteuid() == 0)
        return 0;
    fprintf(stderr, "xcode-select: error: %s must be run as root (e.g. `sudo xcode-select %s`).\n", what, what);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fputs(usage, stderr);
        return 1;
    }
    const char *a = argv[1];
    if (!strcmp(a, "-h") || !strcmp(a, "--help") || !strcmp(a, "-help")) {
        fputs(usage, stdout);
        return 0;
    }
    if (!strcmp(a, "-v") || !strcmp(a, "--version") || !strcmp(a, "-version")) {
        puts("xcode-select version 2410.");
        return 0;
    }
    if (!strcmp(a, "-p") || !strcmp(a, "--print-path") || !strcmp(a, "-print-path")) {
        char dev[PATH_MAX];
        if (!xcselect_get_developer_dir_path(dev, sizeof dev, NULL, NULL, NULL)) {
            fputs("xcode-select: error: unable to get active developer directory, use `sudo xcode-select --switch path/to/Xcode.app` to set one (or see `man xcode-select`)\n", stderr);
            return 2;
        }
        puts(dev);
        return 0;
    }
    if (!strcmp(a, "-r") || !strcmp(a, "--reset") || !strcmp(a, "-reset")) {
        if (need_root("--reset"))
            return 1;
        unlink(LINK_PATH);
        return 0;
    }
    if (!strcmp(a, "--install") || !strcmp(a, "-install")) {
        fputs("xcode-select: error: no installer is available here\n", stderr);
        return 1;
    }
    if (!strcmp(a, "-s") || !strcmp(a, "--switch") || !strcmp(a, "-switch")) {
        char dev[PATH_MAX];
        if (argc < 3) {
            fprintf(stderr, "xcode-select: error: missing argument to '%s'\n", a);
            return 1;
        }
        if (!xcselect_find_developer_contents_from_path(argv[2], dev, sizeof dev, NULL)) {
            fprintf(stderr, "xcode-select: error: invalid developer directory '%s'\n", argv[2]);
            return 1;
        }
        if (need_root("--switch <path>"))
            return 1;
        unlink(LINK_PATH);
        if (symlink(dev, LINK_PATH) != 0) {
            perror("xcode-select: error: unable to write the developer directory link");
            return 1;
        }
        return 0;
    }
    fprintf(stderr, "xcode-select: error: invalid argument '%s'\n%s", a, usage);
    return 1;
}
