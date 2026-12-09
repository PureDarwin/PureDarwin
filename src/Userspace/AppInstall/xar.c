// xar.c - read xar archives, the container of flat installer packages
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "xar.h"
#include "decode.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static uint64_t be(const uint8_t *p, int n)
{
    uint64_t v = 0;

    while (n--)
        v = v << 8 | *p++;
    return v;
}

// copies a tag's text with the five XML entities undone
static char *xmlText(const char *s, const char *end)
{
    char *out = malloc(end - s + 1), *o = out;
    static const struct { const char *e; char c; } ents[] = {
        { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' },
    };

    while (s < end) {
        int done = 0;
        for (size_t i = 0; *s == '&' && i < sizeof(ents) / sizeof(ents[0]); i++) {
            size_t l = strlen(ents[i].e);
            if ((size_t)(end - s) >= l && strncmp(s, ents[i].e, l) == 0) {
                *o++ = ents[i].c;
                s += l;
                done = 1;
                break;
            }
        }
        if (!done)
            *o++ = *s++;
    }
    *o = 0;
    return out;
}

static int tagIs(const char *p, const char *name)
{
    size_t l = strlen(name);

    return strncmp(p, name, l) == 0 && (p[l] == '>' || p[l] == ' ' || p[l] == '/' || p[l] == '\t' || p[l] == '\n');
}

// the value of attr inside the tag starting at p
char *xmlAttr(const char *p, const char *attr)
{
    const char *end = strchr(p, '>');
    size_t l = strlen(attr);

    for (const char *q = p; end && q + l + 2 < end; q++) {
        if ((q[-1] == ' ' || q[-1] == '\t' || q[-1] == '\n') && strncmp(q, attr, l) == 0 && q[l] == '=' &&
            (q[l + 1] == '"' || q[l + 1] == '\'')) {
            const char *v = q + l + 2, *ve = strchr(v, q[l + 1]);
            return ve ? xmlText(v, ve) : NULL;
        }
    }
    return NULL;
}

static void parseToc(struct xar *x, const char *toc)
{
    struct xarFile *stack[64];
    int depth = 0, inData = 0, inEa = 0, cap = 0;
    const char *p = toc;

    while ((p = strchr(p, '<')) != NULL) {
        p++;
        if (tagIs(p, "file")) {
            struct xarFile *f = calloc(1, sizeof(*f));
            f->parent = depth > 0 ? stack[depth - 1] : NULL;
            if (depth < 64)
                stack[depth++] = f;
        } else if (strncmp(p, "/file>", 6) == 0 && depth > 0) {
            struct xarFile *f = stack[--depth];
            char path[4096] = "";
            for (struct xarFile *a = f; a != NULL; a = a->parent) {
                char tmp[4096];
                snprintf(tmp, sizeof(tmp), "%s%s%s", a->name ? a->name : "", path[0] ? "/" : "", path);
                strcpy(path, tmp);
            }
            f->path = strdup(path);
            if (x->count == cap) {
                cap = cap ? cap * 2 : 32;
                x->files = realloc(x->files, cap * sizeof(*x->files));
            }
            x->files[x->count++] = f;
        } else if (tagIs(p, "data")) {
            inData = 1;
        } else if (strncmp(p, "/data>", 6) == 0) {
            inData = 0;
        } else if (tagIs(p, "ea")) {
            inEa = 1;
        } else if (strncmp(p, "/ea>", 4) == 0) {
            inEa = 0;
        } else if (depth > 0 && !inEa) {
            struct xarFile *f = stack[depth - 1];
            const char *v = strchr(p, '>');
            const char *ve = v ? strchr(v + 1, '<') : NULL;

            if (v == NULL || ve == NULL)
                continue;
            if (tagIs(p, "name") && !inData && f->name == NULL)
                f->name = xmlText(v + 1, ve);
            else if (tagIs(p, "type") && !inData)
                f->isDir = strncmp(v + 1, "directory", 9) == 0;
            else if (inData && tagIs(p, "offset"))
                f->offset = strtoull(v + 1, NULL, 10);
            else if (inData && tagIs(p, "length"))
                f->length = strtoull(v + 1, NULL, 10);
            else if (inData && tagIs(p, "size"))
                f->size = strtoull(v + 1, NULL, 10);
            else if (inData && tagIs(p, "encoding"))
                f->encoding = xmlAttr(p, "style");
        }
    }
}

int xarOpen(struct xar *x, const char *path)
{
    int fd = open(path, O_RDONLY);
    struct stat st;

    memset(x, 0, sizeof(*x));
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < 28) {
        if (fd >= 0)
            close(fd);
        return -1;
    }
    x->map = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (x->map == MAP_FAILED)
        return -1;
    x->mapLen = st.st_size;
    if (memcmp(x->map, "xar!", 4) != 0)
        return -1;

    uint64_t hsize = be(x->map + 4, 2), tocC = be(x->map + 8, 8), tocU = be(x->map + 16, 8);
    size_t outLen = 0;
    uint8_t *toc;

    if (hsize + tocC > x->mapLen)
        return -1;
    toc = decodeAll(x->map + hsize, tocC, &outLen, tocU);
    if (toc == NULL)
        return -1;
    x->heap = hsize + tocC;
    x->toc = (char *)toc;
    parseToc(x, x->toc);
    return 0;
}

struct xarFile *xarFind(struct xar *x, const char *path)
{
    for (int i = 0; i < x->count; i++)
        if (strcmp(x->files[i]->path, path) == 0)
            return x->files[i];
    return NULL;
}

uint8_t *xarRead(struct xar *x, struct xarFile *f, size_t *len)
{
    const uint8_t *src = x->map + x->heap + f->offset;

    if (f->isDir || x->heap + f->offset + f->length > x->mapLen)
        return NULL;
    if (f->encoding == NULL || strstr(f->encoding, "octet-stream") != NULL) {
        uint8_t *out = malloc(f->length + 1);
        memcpy(out, src, f->length);
        out[f->length] = 0;
        *len = f->length;
        return out;
    }
    return decodeAll(src, f->length, len, f->size);
}
