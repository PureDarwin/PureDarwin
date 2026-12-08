// Quartz.c - the Quick Look generator calls of a request that has no host to answer them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A generator plug-in is called by a Quick Look host with a request. No host exists here, so a request is
// always seen as cancelled, nothing can be drawn into it and no data representation is stored.

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>

typedef const struct __QLPreviewRequest *QLPreviewRequestRef;
typedef const struct __QLThumbnailRequest *QLThumbnailRequestRef;

void QLPreviewRequestSetDataRepresentation(QLPreviewRequestRef preview, CFDataRef data, CFStringRef contentTypeUTI,
                                           CFDictionaryRef properties)
{
}

Boolean QLPreviewRequestIsCancelled(QLPreviewRequestRef preview) { return true; }
CFBundleRef QLPreviewRequestGetGeneratorBundle(QLPreviewRequestRef preview) { return NULL; }

CGContextRef QLThumbnailRequestCreateContext(QLThumbnailRequestRef thumbnail, CGSize size, Boolean isBitmap, CFDictionaryRef properties)
{
    return NULL;
}

void QLThumbnailRequestFlushContext(QLThumbnailRequestRef thumbnail, CGContextRef context)
{
}

Boolean QLThumbnailRequestIsCancelled(QLThumbnailRequestRef thumbnail) { return true; }
CFBundleRef QLThumbnailRequestGetGeneratorBundle(QLThumbnailRequestRef thumbnail) { return NULL; }
