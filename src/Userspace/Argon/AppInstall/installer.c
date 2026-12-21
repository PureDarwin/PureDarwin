// installer.c - install flat .pkg packages and record receipts
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "decode.h"
#include "xar.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define RECEIPTS "/var/db/receipts"

static int verbose;

static void say(const char *fmt, const char *arg)
{
    printf("installer: ");
    printf(fmt, arg);
    printf("\n");
    fflush(stdout);
}

static uint64_t octal(const char *p, int n)
{
    uint64_t v = 0;

    while (n-- > 0 && *p >= '0' && *p <= '7')
        v = v * 8 + (uint64_t)(*p++ - '0');
    return v;
}

static uint64_t hex(const char *p, int n)
{
    uint64_t v = 0;

    while (n-- > 0) {
        char c = *p++;
        v = v * 16 + (uint64_t)(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
    }
    return v;
}

static void mkparents(char *path)
{
    for (char *s = strchr(path + 1, '/'); s != NULL; s = strchr(s + 1, '/')) {
        *s = 0;
        mkdir(path, 0755);
        *s = '/';
    }
}

// a cpio archive (odc or newc) unpacked under root, each path appended to list
static int cpioExtract(const uint8_t *a, size_t len, const char *root, FILE *list)
{
    size_t off = 0;
    struct { uint64_t ino; char path[PATH_MAX]; } links[256];
    int nlinks = 0;

    while (off + 76 <= len) {
        const char *h = (const char *)a + off;
        uint64_t mode, uid, gid, mtime, nsize, fsize, ino, nlink;
        size_t hdr, pad;

        if (memcmp(h, "070707", 6) == 0) {
            ino = octal(h + 12, 6);
            mode = octal(h + 18, 6);
            uid = octal(h + 24, 6);
            gid = octal(h + 30, 6);
            nlink = octal(h + 36, 6);
            mtime = octal(h + 48, 11);
            nsize = octal(h + 59, 6);
            fsize = octal(h + 65, 11);
            hdr = 76;
            pad = 1;
        } else if (memcmp(h, "070701", 6) == 0 || memcmp(h, "070702", 6) == 0) {
            if (off + 110 > len)
                return -1;
            ino = hex(h + 6, 8);
            mode = hex(h + 14, 8);
            uid = hex(h + 22, 8);
            gid = hex(h + 30, 8);
            nlink = hex(h + 38, 8);
            mtime = hex(h + 46, 8);
            fsize = hex(h + 54, 8);
            nsize = hex(h + 94, 8);
            hdr = 110;
            pad = 4;
        } else {
            fprintf(stderr, "installer: bad cpio header at %zu\n", off);
            return -1;
        }
        const char *name = h + hdr;
        size_t dataOff = (off + hdr + nsize + pad - 1) / pad * pad;
        if (dataOff + fsize > len)
            return -1;
        if (strcmp(name, "TRAILER!!!") == 0)
            break;
        const uint8_t *data = a + dataOff;
        off = (dataOff + fsize + pad - 1) / pad * pad;

        while (name[0] == '.' && name[1] == '/')
            name += 2;
        if (strcmp(name, ".") == 0 || name[0] == 0 || strstr(name, "../") != NULL)
            continue;
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", strcmp(root, "/") == 0 ? "" : root, name);
        mkparents(path);

        if (S_ISDIR(mode)) {
            // a folder that is already there keeps its owner and mode. A package made by a normal user names that
            // user as the owner of /usr too
            struct stat st;
            if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
                if (list)
                    fprintf(list, "%s\n", name);
                continue;
            }
            mkdir(path, mode & 07777);
            chmod(path, mode & 07777);
        } else if (S_ISLNK(mode)) {
            char target[PATH_MAX];
            snprintf(target, sizeof(target), "%.*s", (int)fsize, data);
            unlink(path);
            symlink(target, path);
        } else if (S_ISREG(mode)) {
            int linked = 0;
            for (int i = 0; nlink > 1 && fsize == 0 && i < nlinks; i++) {
                if (links[i].ino == ino) {
                    unlink(path);
                    linked = link(links[i].path, path) == 0;
                }
            }
            if (!linked) {
                unlink(path);
                int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode & 07777);
                if (fd < 0 || write(fd, data, fsize) != (ssize_t)fsize) {
                    fprintf(stderr, "installer: cannot write %s: %s\n", path, strerror(errno));
                    if (fd >= 0)
                        close(fd);
                    return -1;
                }
                close(fd);
                if (nlink > 1 && nlinks < 256) {
                    links[nlinks].ino = ino;
                    snprintf(links[nlinks++].path, PATH_MAX, "%s", path);
                }
            }
        } else {
            continue;
        }
        if (getuid() == 0)
            lchown(path, (uid_t)uid, (gid_t)gid);
        if (!S_ISLNK(mode)) {
            chmod(path, mode & 07777);
            struct timeval tv[2] = { { (time_t)mtime, 0 }, { (time_t)mtime, 0 } };
            utimes(path, tv);
        }
        if (list)
            fprintf(list, "%s\n", name);
        if (verbose)
            printf("installer: %s\n", path);
    }
    return 0;
}

static int runScript(const char *dir, const char *name, const char *pkg, const char *location, const char *target)
{
    char path[PATH_MAX];
    struct stat st;
    pid_t pid;
    int status;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (stat(path, &st) != 0)
        return 0;
    say("Running %s", name);
    chmod(path, st.st_mode | 0755);
    setenv("SCRIPT_NAME", name, 1);
    setenv("PACKAGE_PATH", pkg, 1);
    setenv("INSTALLER_TEMP", dir, 1);
    setenv("DSTVOLUME", target, 1);
    setenv("DSTROOT", location, 1);
    setenv("COMMAND_LINE_INSTALL", "1", 1);
    const char *argv[] = { path, pkg, location, target, target, NULL };
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) == NULL)
        strcpy(cwd, "/");
    chdir(dir);
    int r = posix_spawn(&pid, path, NULL, NULL, (char *const *)argv, environ);
    if (r != 0) {
        // a script without a usable #! still runs under sh
        const char *sh[] = { "/bin/sh", path, pkg, location, target, target, NULL };
        r = posix_spawn(&pid, "/bin/sh", NULL, NULL, (char *const *)sh, environ);
    }
    chdir(cwd);
    if (r != 0)
        return -1;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "installer: %s failed with %d\n", name, WEXITSTATUS(status));
        return -1;
    }
    return 0;
}

static void writeReceipt(const char *id, const char *version, const char *prefix, const char *filesTmp)
{
    char path[PATH_MAX], date[64];
    time_t now = time(NULL);
    FILE *f;

    mkdir("/var/db", 0755);
    mkdir(RECEIPTS, 0755);
    strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ", gmtime(&now));
    snprintf(path, sizeof(path), RECEIPTS "/%s.plist", id);
    f = fopen(path, "w");
    if (f != NULL) {
        fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                   "<plist version=\"1.0\">\n<dict>\n"
                   "\t<key>InstallDate</key>\n\t<date>%s</date>\n"
                   "\t<key>InstallPrefixPath</key>\n\t<string>%s</string>\n"
                   "\t<key>InstallProcessName</key>\n\t<string>installer</string>\n"
                   "\t<key>PackageFileName</key>\n\t<string>%s.pkg</string>\n"
                   "\t<key>PackageIdentifier</key>\n\t<string>%s</string>\n"
                   "\t<key>PackageVersion</key>\n\t<string>%s</string>\n"
                   "</dict>\n</plist>\n",
            date, prefix[0] == '/' ? prefix + 1 : prefix, id, id, version);
        fclose(f);
    }
    // the file list in plain text, PD has no bom tools
    snprintf(path, sizeof(path), RECEIPTS "/%s.files", id);
    rename(filesTmp, path);
}

// one component: PackageInfo, Payload and Scripts under dir ("" for a component package)
static int installComponent(struct xar *x, const char *dir, const char *pkgPath, const char *target)
{
    char key[PATH_MAX], location[PATH_MAX], tmp[PATH_MAX];
    struct xarFile *f;
    size_t len;
    char *info = NULL, *id = NULL, *version = NULL, *loc = NULL;

    snprintf(key, sizeof(key), "%s%sPackageInfo", dir, dir[0] ? "/" : "");
    if ((f = xarFind(x, key)) != NULL && (info = (char *)xarRead(x, f, &len)) != NULL) {
        char *tag = strstr(info, "<pkg-info");
        if (tag) {
            id = xmlAttr(tag, "identifier");
            version = xmlAttr(tag, "version");
            loc = xmlAttr(tag, "install-location");
        }
    }
    if (id == NULL)
        id = strdup(dir[0] ? dir : "unknown");
    if (version == NULL)
        version = strdup("0");
    snprintf(location, sizeof(location), "%s%s", strcmp(target, "/") == 0 ? "" : target, loc ? loc : "/");
    if (location[0] == 0)
        strcpy(location, "/");
    say("Installing %s", id);

    // scripts are unpacked here and run from here. Everybody can write /tmp, so as root it is a folder in one only
    // root can, and its name is never one somebody could have made first
    snprintf(tmp, sizeof(tmp), "%s/installer.XXXXXX", geteuid() == 0 ? "/var/db" : "/tmp");
    if (mkdtemp(tmp) == NULL) {
        fprintf(stderr, "installer: cannot make %s: %s\n", tmp, strerror(errno));
        return -1;
    }
    snprintf(key, sizeof(key), "%s%sScripts", dir, dir[0] ? "/" : "");
    f = xarFind(x, key);
    if (f != NULL) {
        uint8_t *raw = xarRead(x, f, &len), *cpio;
        size_t clen;
        if (raw && (cpio = decodeAll(raw, len, &clen, 0)) != NULL) {
            cpioExtract(cpio, clen, tmp, NULL);
            free(cpio);
        }
        free(raw);
    }
    char files[PATH_MAX];
    snprintf(files, sizeof(files), "%s.files", tmp);
    int result = -1;
    if (runScript(tmp, "preinstall", pkgPath, location, target) != 0)
        goto out;

    snprintf(key, sizeof(key), "%s%sPayload", dir, dir[0] ? "/" : "");
    f = xarFind(x, key);
    FILE *list = fopen(files, "w");
    if (f != NULL) {
        uint8_t *raw = xarRead(x, f, &len), *cpio;
        size_t clen;
        if (raw == NULL || (cpio = decodeAll(raw, len, &clen, f->size)) == NULL) {
            fprintf(stderr, "installer: cannot read the payload of %s\n", id);
            goto out;
        }
        free(raw);
        say("Writing files to %s", location);
        mkdir(location, 0755);
        int r = cpioExtract(cpio, clen, location, list);
        free(cpio);
        if (r != 0)
            goto out;
    }
    if (list)
        fclose(list);
    list = NULL;
    if (runScript(tmp, "postinstall", pkgPath, location, target) != 0)
        goto out;
    writeReceipt(id, version, loc ? loc : "/", files);
    result = 0;
out:
    unlink(files);
    const char *rm[] = { "/bin/rm", "-rf", tmp, NULL };
    pid_t pid;
    if (posix_spawn(&pid, rm[0], NULL, NULL, (char *const *)rm, environ) == 0)
        waitpid(pid, NULL, 0);
    return result;
}

int main(int argc, char **argv)
{
    const char *pkg = NULL, *target = "/";
    int info = 0;
    struct xar x;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-pkg") == 0 && i + 1 < argc)
            pkg = argv[++i];
        else if (strcmp(argv[i], "-target") == 0 && i + 1 < argc)
            target = argv[++i];
        else if (strcmp(argv[i], "-verbose") == 0 || strcmp(argv[i], "-dumplog") == 0)
            verbose = 1;
        else if (strcmp(argv[i], "-pkginfo") == 0)
            info = 1;
    }
    if (pkg == NULL) {
        fprintf(stderr, "usage: installer -pkg path -target / [-verbose] [-pkginfo]\n");
        return 1;
    }
    // "CurrentUserHomeDirectory" and LocalSystem are what scripts pass for the home and boot volumes
    if (strcmp(target, "LocalSystem") == 0)
        target = "/";
    else if (strcmp(target, "CurrentUserHomeDirectory") == 0)
        target = getenv("HOME") ? getenv("HOME") : "/";
    if (xarOpen(&x, pkg) != 0) {
        fprintf(stderr, "installer: Error - %s is not a flat package\n", pkg);
        return 1;
    }

    // a product archive lists its components in Distribution, a component package is one
    char *dirs[64];
    int ndirs = 0;
    struct xarFile *dist = xarFind(&x, "Distribution");
    char *title = NULL;
    if (dist != NULL) {
        size_t len;
        char *d = (char *)xarRead(&x, dist, &len);
        char *t = d ? strstr(d, "<title>") : NULL;
        if (t) {
            char *e = strstr(t, "</title>");
            if (e)
                title = strndup(t + 7, e - t - 7);
        }
        for (char *p = d; p && (p = strstr(p, "<pkg-ref")) != NULL && ndirs < 64; p++) {
            char *gt = strchr(p, '>');
            if (gt == NULL || gt[-1] == '/')
                continue;
            char *e = strstr(gt, "</pkg-ref>");
            if (e == NULL)
                continue;
            char *name = strndup(gt + 1, e - gt - 1);
            char *n = name;
            while (*n == '#' || *n == ' ' || *n == '\n')
                n++;
            // file:./foo.pkg and #foo.pkg both name a component in the archive
            if (strncmp(n, "file:./", 7) == 0)
                n += 7;
            for (char *q = n; *q; q++)
                if (*q == '%' && q[1] == '2' && q[2] == '0')
                    *q = ' ', memmove(q + 1, q + 3, strlen(q + 3) + 1);
            int dup = 0;
            for (int i = 0; i < ndirs; i++)
                dup |= strcmp(dirs[i], n) == 0;
            if (!dup && xarFind(&x, n) != NULL)
                dirs[ndirs++] = strdup(n);
            free(name);
        }
    }
    if (ndirs == 0) {
        for (int i = 0; i < x.count && ndirs < 64; i++)
            if (x.files[i]->isDir && x.files[i]->parent == NULL && strstr(x.files[i]->path, ".pkg"))
                dirs[ndirs++] = x.files[i]->path;
    }
    if (ndirs == 0)
        dirs[ndirs++] = "";

    say("Package name is %s", title ? title : pkg);
    if (info) {
        for (int i = 0; i < ndirs; i++)
            printf("%s\n", dirs[i][0] ? dirs[i] : pkg);
        return 0;
    }
    say("Installing at base path %s", target);
    for (int i = 0; i < ndirs; i++) {
        if (installComponent(&x, dirs[i], pkg, target) != 0) {
            say("The install failed. (%s)", dirs[i][0] ? dirs[i] : pkg);
            return 1;
        }
    }
    say("The install was successful.%s", "");
    return 0;
}
