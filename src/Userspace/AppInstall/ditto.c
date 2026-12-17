// ditto.c - copy directory hierarchies (with optional BOM filtering) and extract zip archives
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

static bool opt_verbose = false;

static void usage(void) {
    fprintf(stderr, "usage: ditto [-vV] [--bom bomfile] [-x -k] [--] src... dst\n");
    exit(2);
}

static int mkdir_p(const char *path, mode_t mode) {
    char tmp[PATH_MAX];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof(tmp))
        return -1;
    memcpy(tmp, path, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
                return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, mode ? mode : 0755) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

static int ensure_parent_dir(const char *path) {
    char tmp[PATH_MAX];
    size_t len = strlen(path);
    if (len >= sizeof(tmp))
        return -1;
    memcpy(tmp, path, len + 1);
    char *slash = strrchr(tmp, '/');
    if (!slash || slash == tmp)
        return 0;
    *slash = '\0';
    return mkdir_p(tmp, 0755);
}

static int copy_entry(const char *src, const char *dst) {
    struct stat st;
    if (lstat(src, &st) != 0) {
        fprintf(stderr, "ditto: %s: %s\n", src, strerror(errno));
        return -1;
    }

    if (S_ISDIR(st.st_mode)) {
        if (mkdir_p(dst, (st.st_mode & 07777) | 0700) != 0) {
            fprintf(stderr, "ditto: mkdir %s: %s\n", dst, strerror(errno));
            return -1;
        }
        return 0;
    }

    if (ensure_parent_dir(dst) != 0) {
        fprintf(stderr, "ditto: parent of %s: %s\n", dst, strerror(errno));
        return -1;
    }

    if (S_ISLNK(st.st_mode)) {
        char target[PATH_MAX];
        ssize_t n = readlink(src, target, sizeof(target) - 1);
        if (n < 0) {
            fprintf(stderr, "ditto: readlink %s: %s\n", src, strerror(errno));
            return -1;
        }
        target[n] = '\0';
        unlink(dst);
        if (symlink(target, dst) != 0) {
            fprintf(stderr, "ditto: symlink %s: %s\n", dst, strerror(errno));
            return -1;
        }
        return 0;
    }

    if (S_ISREG(st.st_mode)) {
        int in = open(src, O_RDONLY);
        if (in < 0) {
            fprintf(stderr, "ditto: open %s: %s\n", src, strerror(errno));
            return -1;
        }
        unlink(dst);
        int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, (st.st_mode & 07777) | 0200);
        if (out < 0) {
            fprintf(stderr, "ditto: create %s: %s\n", dst, strerror(errno));
            close(in);
            return -1;
        }
        char buf[65536];
        ssize_t n;
        while ((n = read(in, buf, sizeof(buf))) > 0) {
            ssize_t off = 0;
            while (off < n) {
                ssize_t w = write(out, buf + off, (size_t)(n - off));
                if (w < 0) {
                    if (errno == EINTR)
                        continue;
                    fprintf(stderr, "ditto: write %s: %s\n", dst, strerror(errno));
                    close(in);
                    close(out);
                    return -1;
                }
                off += w;
            }
        }
        if (n < 0) {
            fprintf(stderr, "ditto: read %s: %s\n", src, strerror(errno));
            close(in);
            close(out);
            return -1;
        }
        fchmod(out, st.st_mode & 07777);
        struct timeval tv[2];
        tv[0].tv_sec = st.st_atimespec.tv_sec;
        tv[0].tv_usec = (suseconds_t)(st.st_atimespec.tv_nsec / 1000);
        tv[1].tv_sec = st.st_mtimespec.tv_sec;
        tv[1].tv_usec = (suseconds_t)(st.st_mtimespec.tv_nsec / 1000);
        futimes(out, tv);
        close(in);
        close(out);
        if (opt_verbose)
            fprintf(stderr, "copying %s -> %s\n", src, dst);
        return 0;
    }

    return 0;
}

static int copy_recursive(const char *src, const char *dst) {
    struct stat st;
    if (lstat(src, &st) != 0) {
        fprintf(stderr, "ditto: %s: %s\n", src, strerror(errno));
        return -1;
    }
    if (copy_entry(src, dst) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode))
        return 0;

    DIR *d = opendir(src);
    if (!d) {
        fprintf(stderr, "ditto: opendir %s: %s\n", src, strerror(errno));
        return -1;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char csrc[PATH_MAX], cdst[PATH_MAX];
        snprintf(csrc, sizeof(csrc), "%s/%s", src, ent->d_name);
        snprintf(cdst, sizeof(cdst), "%s/%s", dst, ent->d_name);
        if (copy_recursive(csrc, cdst) != 0) {
            closedir(d);
            return -1;
        }
    }
    closedir(d);
    return 0;
}

static int copy_with_bom(const char *bom_path, const char *src_root, const char *dst_root) {
    FILE *f = fopen(bom_path, "rb");
    if (!f) {
        fprintf(stderr, "ditto: %s: %s\n", bom_path, strerror(errno));
        return -1;
    }
    if (mkdir_p(dst_root, 0755) != 0) {
        fprintf(stderr, "ditto: mkdir %s: %s\n", dst_root, strerror(errno));
        fclose(f);
        return -1;
    }

    char line[PATH_MAX + 64];
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (first) {
            first = false;
            if (strcmp(line, "PD_BOM1") == 0)
                continue;
        }
        if (len == 0)
            continue;
        const char *rel = line;
        if (strcmp(rel, ".") == 0 || strcmp(rel, "./") == 0)
            continue;
        if (strncmp(rel, "./", 2) == 0)
            rel += 2;
        if (rel[0] == '\0')
            continue;
        char spath[PATH_MAX], dpath[PATH_MAX];
        snprintf(spath, sizeof(spath), "%s/%s", src_root, rel);
        snprintf(dpath, sizeof(dpath), "%s/%s", dst_root, rel);
        if (copy_entry(spath, dpath) != 0) {
            fclose(f);
            return -1;
        }
    }
    fclose(f);
    return 0;
}

static int extract_zip(const char *zip_path, const char *dst_dir) {
    if (mkdir_p(dst_dir, 0755) != 0) {
        fprintf(stderr, "ditto: mkdir %s: %s\n", dst_dir, strerror(errno));
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        perror("ditto: fork");
        return -1;
    }
    if (pid == 0) {
        const char *unzip = access("/bin/unzip", X_OK) == 0 ? "/bin/unzip" : "/usr/bin/unzip";
        execl(unzip, "unzip", "-q", "-o", zip_path, "-d", dst_dir, (char *)NULL);
        execlp("unzip", "unzip", "-q", "-o", zip_path, "-d", dst_dir, (char *)NULL);
        perror("ditto: unzip");
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

int main(int argc, char **argv) {
    const char *bom_path = NULL;
    bool opt_extract = false;
    bool opt_pkzip = false;
    int i = 1;

    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        if (strcmp(argv[i], "--bom") == 0 && i + 1 < argc) {
            bom_path = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "--norsrc") == 0 || strcmp(argv[i], "--rsrc") == 0 ||
                   strcmp(argv[i], "--noextattr") == 0 || strcmp(argv[i], "--extattr") == 0 ||
                   strcmp(argv[i], "--noqtn") == 0 || strcmp(argv[i], "--noacl") == 0 ||
                   strcmp(argv[i], "--keepParent") == 0 || strcmp(argv[i], "--sequesterRsrc") == 0) {
            i++;
        } else if (strcmp(argv[i], "--arch") == 0 && i + 1 < argc) {
            i += 2;
        } else if (argv[i][0] == '-' && argv[i][1] != '-') {
            for (const char *p = argv[i] + 1; *p; p++) {
                if (*p == 'v' || *p == 'V')
                    opt_verbose = true;
                else if (*p == 'x')
                    opt_extract = true;
                else if (*p == 'k')
                    opt_pkzip = true;
                else if (*p == 'X' || *p == 'r')
                    ;
                else
                    usage();
            }
            i++;
        } else {
            usage();
        }
    }

    if (argc - i < 2)
        usage();

    const char *dst = argv[argc - 1];
    int nsrc = argc - 1 - i;

    if (opt_extract && opt_pkzip) {
        if (nsrc != 1)
            usage();
        return extract_zip(argv[i], dst) == 0 ? 0 : 1;
    }

    if (bom_path) {
        if (nsrc != 1)
            usage();
        return copy_with_bom(bom_path, argv[i], dst) == 0 ? 0 : 1;
    }

    for (int s = 0; s < nsrc; s++) {
        if (copy_recursive(argv[i + s], dst) != 0)
            return 1;
    }
    return 0;
}
