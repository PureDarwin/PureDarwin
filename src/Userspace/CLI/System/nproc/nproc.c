// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// nproc: print the number of processors available to the process, from sysctl(3).
// Darwin has no CPU affinity, so the count is the machine's logical CPUs.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

static void usage(FILE *out)
{
    fprintf(out, "usage: nproc [--all] [--ignore=N]\n");
}

int main(int argc, char **argv)
{
    long ignore = 0;
    int i;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (strcmp(arg, "--all") == 0) {
            continue;
        } else if (strncmp(arg, "--ignore=", 9) == 0) {
            char *end;
            long value;

            errno = 0;
            value = strtol(arg + 9, &end, 10);
            if (errno != 0 || end == arg + 9 || *end != '\0' || value < 0) {
                fprintf(stderr, "nproc: invalid number: '%s'\n", arg + 9);
                return 1;
            }
            ignore = value;
        } else if (strcmp(arg, "--help") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(arg, "--version") == 0) {
            puts("nproc (PureDarwin) 0.1");
            return 0;
        } else {
            fprintf(stderr, "nproc: invalid option -- '%s'\n", arg);
            fprintf(stderr, "Try 'nproc --help' for more information.\n");
            return 1;
        }
    }

    int ncpu = 0;
    size_t len = sizeof(ncpu);
    if (sysctlbyname("hw.ncpu", &ncpu, &len, NULL, 0) != 0 || ncpu < 1) {
        perror("nproc: sysctl hw.ncpu");
        return 1;
    }

    long count = (long)ncpu - ignore;
    if (count < 1)
        count = 1;
    printf("%ld\n", count);
    return 0;
}
