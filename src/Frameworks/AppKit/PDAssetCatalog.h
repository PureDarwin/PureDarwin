// PDAssetCatalog.h - reads the compiled asset catalog (Assets.car) an app bundle carries
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDASSETCATALOG_H
#define PDASSETCATALOG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PDAssetCatalog PDAssetCatalog;

// one decoded image: premultiplied RGBA, top row first
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t scale;
    uint8_t *rgba;
} PDAssetBitmap;

PDAssetCatalog *PDAssetCatalogOpen(const char *path);
void PDAssetCatalogClose(PDAssetCatalog *catalog);

// whether the catalog names an image or colour of that name
int PDAssetCatalogHasName(PDAssetCatalog *catalog, const char *name);

// the bitmaps of a named image, one per scale, smallest first, in the dark variant when dark is set
size_t PDAssetCatalogCopyBitmaps(PDAssetCatalog *catalog, const char *name, int dark, PDAssetBitmap *out, size_t max);
void PDAssetBitmapFree(PDAssetBitmap *bitmap);

// a named image kept as a PDF, JPEG, PNG or HEIF file, borrowed from the catalog, largest scale first
int PDAssetCatalogGetData(PDAssetCatalog *catalog, const char *name, int dark, const void **bytes, size_t *length, uint32_t *scale);

// a named data set's bytes, borrowed from the catalog, with its type identifier when the catalog keeps one
int PDAssetCatalogGetRawData(PDAssetCatalog *catalog, const char *name, const void **bytes, size_t *length, const char **type);

// a named colour as sRGB components, 1 when found
int PDAssetCatalogGetColor(PDAssetCatalog *catalog, const char *name, int dark, double rgba[4]);

#ifdef __cplusplus
}
#endif

#ifdef __OBJC__
@class NSBundle, NSColor, NSData, NSImage, NSString;

// the bundle's Assets.car image or colour of that name for the current appearance, nil when it has none
NSImage *PDAssetCatalogImageNamed(NSBundle *bundle, NSString *name);
NSColor *PDAssetCatalogColorNamed(NSBundle *bundle, NSString *name);
NSData *PDAssetCatalogDataNamed(NSBundle *bundle, NSString *name, NSString **type);
#endif

#endif
