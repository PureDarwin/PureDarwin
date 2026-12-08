// ImageIOMetadata.c - image metadata as a dictionary of paths to values; writers take it and leave it out of the file
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>

typedef struct CGImageDestination *CGImageDestinationRef;
typedef struct CGImage *CGImageRef;
typedef CFMutableDictionaryRef CGMutableImageMetadataRef;
typedef CFDictionaryRef CGImageMetadataRef;

extern void CGImageDestinationAddImage(CGImageDestinationRef dest, CGImageRef image, CFDictionaryRef properties);

CGMutableImageMetadataRef CGImageMetadataCreateMutable(void)
{
    return CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

CGMutableImageMetadataRef CGImageMetadataCreateMutableCopy(CGImageMetadataRef metadata)
{
    return metadata ? CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, metadata) : CGImageMetadataCreateMutable();
}

// the parent tag is unused here, paths are kept as plain keys
bool CGImageMetadataSetValueWithPath(CGMutableImageMetadataRef metadata, const void *parent, CFStringRef path, CFTypeRef value)
{
    if (metadata == NULL || path == NULL || value == NULL)
        return false;
    CFDictionarySetValue(metadata, path, value);
    return true;
}

CFTypeRef CGImageMetadataCopyStringValueWithPath(CGImageMetadataRef metadata, const void *parent, CFStringRef path)
{
    CFTypeRef value = metadata && path ? CFDictionaryGetValue(metadata, path) : NULL;

    return value && CFGetTypeID(value) == CFStringGetTypeID() ? CFRetain(value) : NULL;
}

// no encoder here writes XMP, so the image goes out without its metadata
void CGImageDestinationAddImageAndMetadata(CGImageDestinationRef dest, CGImageRef image, CGImageMetadataRef metadata,
                                           CFDictionaryRef options)
{
    CGImageDestinationAddImage(dest, image, options);
}
