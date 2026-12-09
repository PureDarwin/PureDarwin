// ArchiveUtility.c - expand zip, tar and xip archives next to themselves, as Archive Utility does
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "pdai.h"

#include <dirent.h>
#include <errno.h>
#include <fts.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

extern char **environ;

// argv run in dir, for xip which expands into the current directory
static int runIn(const char *dir, const char *const argv[])
{
    pid_t pid = fork();
    int status;

    if (pid < 0)
        return -1;
    if (pid == 0) {
        if (chdir(dir) != 0)
            _exit(127);
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int run(const char *const argv[])
{
    pid_t pid;
    int status;

    if (posix_spawn(&pid, argv[0], NULL, NULL, (char *const *)argv, environ) != 0)
        return -1;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// the tool in /usr/bin, else in /bin where PD puts some
static const char *tool(const char *name)
{
    static char path[64];

    snprintf(path, sizeof(path), "/usr/bin/%s", name);
    if (access(path, X_OK) != 0)
        snprintf(path, sizeof(path), "/bin/%s", name);
    return path;
}

static int hasSuffix(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);

    return a >= b && strcasecmp(s + a - b, suffix) == 0;
}

// downloads come quarantined on macOS, nothing here checks the flag so it is dropped
static void clearQuarantine(const char *root)
{
    char *paths[] = { (char *)root, NULL };
    FTS *fts = fts_open(paths, FTS_PHYSICAL | FTS_NOCHDIR, NULL);
    FTSENT *e;

    while (fts != NULL && (e = fts_read(fts)) != NULL)
        if (e->fts_info != FTS_DP)
            removexattr(e->fts_path, "com.apple.quarantine", XATTR_NOFOLLOW);
    if (fts)
        fts_close(fts);
}

// a free name in dir: base, then "base 2" and on
static void freeName(const char *dir, const char *base, char *out, size_t len)
{
    struct stat st;

    snprintf(out, len, "%s/%s", dir, base);
    for (int i = 2; lstat(out, &st) == 0; i++)
        snprintf(out, len, "%s/%s %d", dir, base, i);
}

static int expand(const char *archive)
{
    char real[PATH_MAX], dir[PATH_MAX], base[NAME_MAX + 1], work[PATH_MAX];
    const char *exts[] = { ".xip", ".zip", ".tar.gz", ".tgz", ".tar.bz2", ".tbz", ".tar.xz", ".txz", ".tar", NULL };
    int zip, xip, failed = 0, n = 0;
    DIR *d;
    struct dirent *de;
    char only[NAME_MAX + 1] = "";

    if (realpath(archive, real) == NULL)
        return -1;
    snprintf(dir, sizeof(dir), "%s", real);
    *strrchr(dir, '/') = 0;
    if (dir[0] == 0)
        strcpy(dir, "/");
    snprintf(base, sizeof(base), "%s", strrchr(real, '/') + 1);
    for (int i = 0; exts[i] != NULL; i++) {
        if (hasSuffix(base, exts[i])) {
            base[strlen(base) - strlen(exts[i])] = 0;
            break;
        }
    }
    zip = hasSuffix(real, ".zip");
    xip = hasSuffix(real, ".xip");

    // unpacked into a hidden folder first, then moved out under free names. Where the user cannot write
    // (/Applications) it is a private folder and the install helper moves the app in, after asking
    int priv = pdai_needs_helper(dir);
    if (priv) {
        const char *tmp = getenv("TMPDIR");

        snprintf(work, sizeof(work), "%s/ArchiveUtility.XXXXXX", tmp && tmp[0] == '/' ? tmp : "/tmp");
        if (mkdtemp(work) == NULL)
            return -1;
    } else {
        snprintf(work, sizeof(work), "%s/.%s.expanding.%d", dir, base, getpid());
        if (mkdir(work, 0755) != 0)
            return -1;
    }
    if (xip) {
        // xip checks the table of contents and Apple's signature and refuses an archive whose signature is bad,
        // it prints "PROGRESS n" lines on the way (there is no progress window yet, they go to the log)
        const char *argv[] = { tool("xip"), "--expand", "--progress=lines", real, NULL };
        if (runIn(work, argv) != 0) {
            fprintf(stderr, "Archive Utility: xip could not expand %s\n", real);
            failed = 1;
        }
    } else if (zip) {
        const char *argv[] = { tool("unzip"), "-q", "-o", real, "-d", work, NULL };
        if (run(argv) != 0)
            fprintf(stderr, "Archive Utility: unzip reported a problem with %s\n", real);
    } else {
        const char *argv[] = { tool("tar"), "-xf", real, "-C", work, NULL };
        if (run(argv) != 0)
            fprintf(stderr, "Archive Utility: tar reported a problem with %s\n", real);
    }
    clearQuarantine(work);
    // the resource fork folder macOS zips carry
    char junk[PATH_MAX];
    snprintf(junk, sizeof(junk), "%s/__MACOSX", work);
    struct stat jst;
    if (lstat(junk, &jst) == 0) {
        const char *argv[] = { "/bin/rm", "-rf", junk, NULL };
        run(argv);
    }

    // one item comes out as itself, several go together in a folder named for the archive
    if ((d = opendir(work)) == NULL)
        return -1;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        n++;
        snprintf(only, sizeof(only), "%s", de->d_name);
    }
    closedir(d);
    if (n == 0 || failed) {
        // a half expanded xip is not left behind
        const char *argv[] = { "/bin/rm", "-rf", work, NULL };
        run(argv);
        return -1;
    }
    char from[PATH_MAX], to[PATH_MAX];
    if (priv) {
        pdai_session *session = NULL;
        int err = EINVAL;
        size_t len = strlen(only);

        snprintf(from, sizeof(from), "%s/%s", work, only);
        freeName(dir, only, to, sizeof(to));
        // the helper installs apps, and names a free one itself: "App 2.app" keeps its extension
        if (n == 1 && len >= 5 && strcmp(only + len - 4, ".app") == 0) {
            snprintf(to, sizeof(to), "%s/%s", dir, only);
            for (int i = 2; lstat(to, &(struct stat){0}) == 0; i++)
                snprintf(to, sizeof(to), "%s/%.*s %d.app", dir, (int)(len - 4), only, i);
            err = pdai_open(&session);
            if (err == 0)
                err = pdai_copy(session, from, to);
            if (session)
                pdai_close(session);
        }
        const char *rmargv[] = { "/bin/rm", "-rf", work, NULL };
        run(rmargv);
        if (err != 0) {
            fprintf(stderr, "Archive Utility: could not install into %s: %s\n", dir, strerror(err));
            return -1;
        }
        printf("%s\n", to);
        return 0;
    }
    if (n == 1) {
        snprintf(from, sizeof(from), "%s/%s", work, only);
        freeName(dir, only, to, sizeof(to));
        rename(from, to);
        rmdir(work);
    } else {
        freeName(dir, base, to, sizeof(to));
        rename(work, to);
    }
    printf("%s\n", to);
    return 0;
}

int main(int argc, char **argv)
{
    int status = 0;

    for (int i = 1; i < argc; i++)
        if (argv[i][0] != '-' && expand(argv[i]) != 0)
            status = 1;
    return status;
}
