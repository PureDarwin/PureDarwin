// ImageIOSource.c - the image source calls CoreGraphics' CGImageSource leaves to ImageIO: thumbnails, status and
// container properties
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// a source here decodes its whole data when made, so every image it counts is complete and there is no cache to drop

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreGraphics/CGImageSource.h>
#include <math.h>

extern const CFStringRef kCGImageSourceThumbnailMaxPixelSize;
extern const CFStringRef kCGImagePropertyGIFDictionary, kCGImagePropertyGIFLoopCount;

CFDictionaryRef CGImageSourceCopyProperties(CGImageSourceRef isrc, CFDictionaryRef options)
{
    if (isrc == NULL)
        return NULL;
    // the one container property known here is a GIF's loop count, which its images carry too
    CFDictionaryRef image = CGImageSourceCopyPropertiesAtIndex(isrc, 0, NULL);
    CFDictionaryRef gif = image ? CFDictionaryGetValue(image, kCGImagePropertyGIFDictionary) : NULL;
    const void *loops = gif ? CFDictionaryGetValue(gif, kCGImagePropertyGIFLoopCount) : NULL;
    const void *keys[] = { kCGImagePropertyGIFLoopCount };
    CFDictionaryRef inner = CFDictionaryCreate(NULL, keys, &loops, loops ? 1 : 0, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    const void *outerKeys[] = { kCGImagePropertyGIFDictionary }, *outerValues[] = { inner };
    CFDictionaryRef all = CFDictionaryCreate(NULL, outerKeys, outerValues, gif ? 1 : 0, &kCFTypeDictionaryKeyCallBacks,
                                             &kCFTypeDictionaryValueCallBacks);

    CFRelease(inner);
    if (image)
        CFRelease(image);
    return all;
}

int32_t CGImageSourceGetStatusAtIndex(CGImageSourceRef isrc, size_t index)
{
    if (isrc == NULL)
        return -1; // kCGImageStatusInvalidData
    return index < CGImageSourceGetCount(isrc) ? 0 : -1; // kCGImageStatusComplete
}

int32_t CGImageSourceGetStatus(CGImageSourceRef isrc)
{
    return isrc != NULL && CGImageSourceGetCount(isrc) > 0 ? 0 : -1;
}

void CGImageSourceRemoveCacheAtIndex(CGImageSourceRef isrc, size_t index) { }

// the image scaled so its longer side is at most the requested size, the full image when no size is given
CGImageRef CGImageSourceCreateThumbnailAtIndex(CGImageSourceRef isrc, size_t index, CFDictionaryRef options)
{
    CGImageRef image = isrc ? CGImageSourceCreateImageAtIndex(isrc, index, NULL) : NULL;
    CFNumberRef maxNumber = options ? CFDictionaryGetValue(options, kCGImageSourceThumbnailMaxPixelSize) : NULL;
    double maxSize = 0;
    if (image == NULL || maxNumber == NULL || !CFNumberGetValue(maxNumber, kCFNumberDoubleType, &maxSize) || maxSize <= 0)
        return image;
    size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
    double scale = maxSize / (double)(w > h ? w : h);
    if (scale >= 1)
        return image;
    size_t tw = (size_t)fmax(1, round(w * scale)), th = (size_t)fmax(1, round(h * scale));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, tw, th, 8, 0, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if (ctx == NULL)
        return image;
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    CGContextDrawImage(ctx, CGRectMake(0, 0, tw, th), image);
    CGImageRef thumb = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    CGImageRelease(image);
    return thumb;
}
