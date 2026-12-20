// catalog_test.c - checks the asset catalog reader against what macOS returns for the same catalog
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// usage: catalog_test test.car expected.txt
// Grey images are checked to within one step: macOS converts grey to RGB when it draws them.

#include "PDAssetCatalog.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t fnv1a(const uint8_t *p, size_t n)
{
    uint32_t h = 0x811c9dc5;
    while (n--)
        h = (h ^ *p++) * 0x01000193;
    return h;
}

static int checkImage(PDAssetCatalog *c, char *line)
{
    char name[256], appearance[16], hash[16];
    unsigned w, h, scale;
    int used;
    if (sscanf(line, "image %255s %15s %u %u %u %15s %n", name, appearance, &w, &h, &scale, hash, &used) != 6)
        return 1;
    PDAssetBitmap b[3];
    size_t n = PDAssetCatalogCopyBitmaps(c, name, !strcmp(appearance, "dark"), b, 3), k;
    const PDAssetBitmap *found = NULL;
    for (k = 0; k < n; k++)
        if (b[k].width == w && b[k].height == h && b[k].scale == scale)
            found = &b[k];
    int failed = 0, tolerance = strcmp(hash, "-") ? 0 : 1;
    if (!found) {
        printf("FAIL %s %s: no %ux%u bitmap at %ux\n", name, appearance, w, h, scale);
        failed = 1;
    } else if (!tolerance && fnv1a(found->rgba, (size_t)w * h * 4) != (uint32_t)strtoul(hash, NULL, 16)) {
        printf("FAIL %s %s %ux%u: pixels differ from macOS\n", name, appearance, w, h);
        failed = 1;
    }
    for (char *p = line + used; found && *p;) {
        unsigned x, y, v[4];
        int len;
        if (sscanf(p, "%u,%u=%u,%u,%u,%u%n", &x, &y, &v[0], &v[1], &v[2], &v[3], &len) != 6)
            break;
        const uint8_t *px = found->rgba + ((size_t)y * w + x) * 4;
        for (int i = 0; i < 4; i++)
            if (abs((int)px[i] - (int)v[i]) > tolerance) {
                printf("FAIL %s %s (%u,%u): %d,%d,%d,%d, macOS %u,%u,%u,%u\n", name, appearance, x, y, px[0], px[1], px[2], px[3], v[0], v[1], v[2], v[3]);
                failed = 1;
                break;
            }
        p += len;
        while (*p == ' ' || *p == '\n')
            p++;
    }
    if (!failed)
        printf("ok   %s %s %ux%u @%ux\n", name, appearance, w, h, scale);
    for (k = 0; k < n; k++)
        PDAssetBitmapFree(&b[k]);
    return failed;
}

static int checkColor(PDAssetCatalog *c, const char *line)
{
    char name[256], appearance[16];
    double want[4], got[4];
    if (sscanf(line, "color %255s %15s %lf %lf %lf %lf", name, appearance, &want[0], &want[1], &want[2], &want[3]) != 6)
        return 1;
    if (!PDAssetCatalogGetColor(c, name, !strcmp(appearance, "dark"), got)) {
        printf("FAIL colour %s %s: missing\n", name, appearance);
        return 1;
    }
    for (int i = 0; i < 4; i++)
        if (fabs(got[i] - want[i]) > 0.0001) {
            printf("FAIL colour %s %s: %.4f %.4f %.4f %.4f\n", name, appearance, got[0], got[1], got[2], got[3]);
            return 1;
        }
    printf("ok   colour %s %s\n", name, appearance);
    return 0;
}

int main(int argc, char **argv)
{
    PDAssetCatalog *c = argc == 3 ? PDAssetCatalogOpen(argv[1]) : NULL;
    FILE *f = argc == 3 ? fopen(argv[2], "r") : NULL;
    char line[4096];
    int failed = 0;
    if (!c || !f) {
        fprintf(stderr, "usage: catalog_test test.car expected.txt\n");
        return 2;
    }
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "image ", 6))
            failed += checkImage(c, line);
        else if (!strncmp(line, "color ", 6))
            failed += checkColor(c, line);
    }
    if (PDAssetCatalogHasName(c, "no-such-image"))
        printf("FAIL a name the catalog lacks was found\n"), failed++;
    fclose(f);
    PDAssetCatalogClose(c);
    printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
