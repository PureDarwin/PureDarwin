// DiskImageMounter.c - attach each disk image it is opened with and show its volumes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreServices/CoreServices.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static void reveal(const char *path)
{
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), true);

    if (u != NULL) {
        LSOpenCFURLRef(u, NULL);
        CFRelease(u);
    }
}

int main(int argc, char **argv)
{
    int status = 0;

    for (int i = 1; i < argc; i++) {
        char cmd[PATH_MAX + 64], line[PATH_MAX + 128];
        FILE *p;

        if (argv[i][0] == '-')
            continue;
        // hdiutil prints one line per slice, its mount point in the last column
        snprintf(cmd, sizeof(cmd), "/usr/bin/hdiutil attach '%s'", argv[i]);
        if (strchr(argv[i], '\'') != NULL || (p = popen(cmd, "r")) == NULL) {
            status = 1;
            continue;
        }
        while (fgets(line, sizeof(line), p) != NULL) {
            char *mnt = strstr(line, "\t/Volumes/");
            fputs(line, stderr);
            if (mnt != NULL) {
                mnt[strcspn(mnt, "\n")] = 0;
                reveal(mnt + 1);
            }
        }
        if (pclose(p) != 0)
            status = 1;
    }
    return status;
}
