// mkbom.c - create a bill-of-materials file from a file list or directory tree
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void usage(void) {
    fprintf(stderr, "usage: mkbom [-s] [-i filelist] [-u uid] [-g gid] [--] [source] bomfile\n");
    exit(2);
}

static int walk_dir(const char *root, const char *rel, FILE *out) {
    char full[PATH_MAX];
    if (strcmp(rel, ".") == 0)
        snprintf(full, sizeof(full), "%s", root);
    else
        snprintf(full, sizeof(full), "%s/%s", root, rel + 2);

    fprintf(out, "%s\n", rel);

    struct stat st;
    if (lstat(full, &st) != 0 || !S_ISDIR(st.st_mode))
        return 0;

    DIR *d = opendir(full);
    if (!d)
        return -1;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char child[PATH_MAX];
        if (strcmp(rel, ".") == 0)
            snprintf(child, sizeof(child), "./%s", ent->d_name);
        else
            snprintf(child, sizeof(child), "%s/%s", rel, ent->d_name);
        if (walk_dir(root, child, out) != 0) {
            closedir(d);
            return -1;
        }
    }
    closedir(d);
    return 0;
}

int main(int argc, char **argv) {
    const char *filelist = NULL;
    int i = 1;

    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "-h") == 0) {
            i++;
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            filelist = argv[i + 1];
            i += 2;
        } else if ((strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "-g") == 0) && i + 1 < argc) {
            i += 2;
        } else {
            usage();
        }
    }

    const char *src = NULL;
    const char *bom = NULL;
    if (filelist) {
        if (i >= argc)
            usage();
        bom = argv[i];
    } else {
        if (i + 1 >= argc)
            usage();
        src = argv[i];
        bom = argv[i + 1];
    }

    FILE *out = fopen(bom, "wb");
    if (!out) {
        fprintf(stderr, "mkbom: %s: %s\n", bom, strerror(errno));
        return 1;
    }
    fprintf(out, "PD_BOM1\n");

    if (filelist) {
        FILE *in = strcmp(filelist, "-") == 0 ? stdin : fopen(filelist, "rb");
        if (!in) {
            fprintf(stderr, "mkbom: %s: %s\n", filelist, strerror(errno));
            fclose(out);
            return 1;
        }
        char line[PATH_MAX + 64];
        while (fgets(line, sizeof(line), in)) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                line[--len] = '\0';
            if (len == 0)
                continue;
            char *tab = strchr(line, '\t');
            if (tab)
                *tab = '\0';
            fprintf(out, "%s\n", line);
        }
        if (in != stdin)
            fclose(in);
    } else {
        if (walk_dir(src, ".", out) != 0) {
            fprintf(stderr, "mkbom: %s: %s\n", src, strerror(errno));
            fclose(out);
            return 1;
        }
    }

    if (fclose(out) != 0) {
        fprintf(stderr, "mkbom: %s: %s\n", bom, strerror(errno));
        return 1;
    }
    return 0;
}
