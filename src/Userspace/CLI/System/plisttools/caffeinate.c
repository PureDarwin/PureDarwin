// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// caffeinate: keep the system awake while a command runs, for -t seconds, until process -w exits, or
// until interrupted, as caffeinate(8) on macOS describes. PureDarwin has no idle sleep to hold off yet,
// so the assertion flags (-d -i -m -s -u) are taken and the waiting is what remains

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static void usage(void)
{
    fputs("usage: caffeinate [-disum] [-t timeout] [-w pid] [utility arguments...]\n", stderr);
    exit(1);
}

int main(int argc, char **argv)
{
    long timeout = -1;
    pid_t waitpid_for = 0;
    int c;

    while ((c = getopt(argc, argv, "+dimsut:w:")) != -1) {
        switch (c) {
        case 'd': case 'i': case 'm': case 's': case 'u':
            break;
        case 't': {
            char *end;
            timeout = strtol(optarg, &end, 10);
            if (*optarg == 0 || *end != 0 || timeout < 0)
                usage();
            break;
        }
        case 'w': {
            char *end;
            waitpid_for = (pid_t)strtol(optarg, &end, 10);
            if (*optarg == 0 || *end != 0 || waitpid_for <= 0)
                usage();
            break;
        }
        default:
            usage();
        }
    }
    argc -= optind;
    argv += optind;

    if (argc > 0) {
        pid_t pid;
        int status, err = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ);
        if (err != 0) {
            fprintf(stderr, "caffeinate: %s: %s\n", argv[0], strerror(err));
            return 1;
        }
        while (waitpid(pid, &status, 0) < 0)
            if (errno != EINTR)
                return 1;
        return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
    if (waitpid_for > 0) {
        long waited = 0;
        while (kill(waitpid_for, 0) == 0 || errno == EPERM) {
            if (timeout >= 0 && waited >= timeout)
                return 0;
            sleep(1);
            waited++;
        }
        return 0;
    }
    if (timeout >= 0) {
        while (timeout > 0)
            timeout = (long)sleep((unsigned int)timeout);
        return 0;
    }
    for (;;)
        pause();
}
