// xar.h - read xar archives, the container of flat installer packages
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef XAR_H
#define XAR_H

#include <stddef.h>
#include <stdint.h>

struct xarFile {
    struct xarFile *parent;
    char *name;
    char *path;
    char *encoding;
    uint64_t offset, length, size;
    int isDir;
};

struct xar {
    const uint8_t *map;
    size_t mapLen;
    uint64_t heap;
    char *toc;
    struct xarFile **files;
    int count;
};

int xarOpen(struct xar *x, const char *path);
struct xarFile *xarFind(struct xar *x, const char *path);
// the file's bytes decoded and NUL terminated, caller frees
uint8_t *xarRead(struct xar *x, struct xarFile *f, size_t *len);
char *xmlAttr(const char *tag, const char *attr);

#endif
