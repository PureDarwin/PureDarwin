// CMSampleBuffer.c - block buffers, format descriptions, sample buffers, attachments and timebases
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "CMSampleBuffer.h"
#include <CoreFoundation/CFRuntime.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

const CMSampleTimingInfo kCMTimingInfoInvalid = { { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } };

const CFStringRef kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms = CFSTR("SampleDescriptionExtensionAtoms");
const CFStringRef kCMFormatDescriptionExtension_VerbatimSampleDescription = CFSTR("VerbatimSampleDescription");
const CFStringRef kCMFormatDescriptionExtension_FullRangeVideo = CFSTR("FullRangeVideo");
const CFStringRef kCMFormatDescriptionExtension_ColorPrimaries = CFSTR("CVImageBufferColorPrimaries");
const CFStringRef kCMFormatDescriptionExtension_TransferFunction = CFSTR("CVImageBufferTransferFunction");
const CFStringRef kCMFormatDescriptionExtension_YCbCrMatrix = CFSTR("CVImageBufferYCbCrMatrix");
const CFStringRef kCMFormatDescriptionExtension_ContainsAlphaChannel = CFSTR("ContainsAlphaChannel");
const CFStringRef kCMSampleAttachmentKey_NotSync = CFSTR("NotSync");
const CFStringRef kCMSampleAttachmentKey_DependsOnOthers = CFSTR("DependsOnOthers");
const CFStringRef kCMSampleAttachmentKey_IsDependedOnByOthers = CFSTR("IsDependedOnByOthers");
const CFStringRef kCMSampleAttachmentKey_DisplayImmediately = CFSTR("DisplayImmediately");
const CFStringRef kCMSampleAttachmentKey_DoNotDisplay = CFSTR("DoNotDisplay");

#define DEFINE_CLASS(type, name, finalize)                                                        \
    static CFTypeID s##type##ID;                                                                  \
    static const CFRuntimeClass s##type##Class = { 0, name, NULL, NULL, finalize, NULL, NULL, NULL, NULL }; \
    static void register##type(void) { s##type##ID = _CFRuntimeRegisterClass(&s##type##Class); } \
    static CFTypeID type##ID(void)                                                                \
    {                                                                                             \
        static pthread_once_t once = PTHREAD_ONCE_INIT;                                           \
        pthread_once(&once, register##type);                                                      \
        return s##type##ID;                                                                       \
    }

static void *createInstance(CFAllocatorRef allocator, CFTypeID type, size_t size)
{
    return (void *)_CFRuntimeCreateInstance(allocator, type, size - sizeof(CFRuntimeBase), NULL);
}

static Boolean isA(CFTypeRef cf, CFTypeID type)
{
    return cf != NULL && CFGetTypeID(cf) == type;
}

// a block buffer is one contiguous block, owned through an allocator, a custom source or not at all
struct OpaqueCMBlockBuffer {
    CFRuntimeBase base;
    uint8_t *block;
    size_t blockLength, offset, length;
    CFAllocatorRef blockAllocator;
    CMBlockBufferCustomBlockSource source;
    Boolean hasSource;
};

static void blockBufferFinalize(CFTypeRef cf)
{
    struct OpaqueCMBlockBuffer *b = (struct OpaqueCMBlockBuffer *)cf;

    if (b->hasSource) {
        if (b->source.FreeBlock)
            b->source.FreeBlock(b->source.refCon, b->block, b->blockLength);
    } else if (b->blockAllocator && b->block) {
        CFAllocatorDeallocate(b->blockAllocator, b->block);
    }
    if (b->blockAllocator)
        CFRelease(b->blockAllocator);
}

DEFINE_CLASS(BlockBuffer, "CMBlockBuffer", blockBufferFinalize)

CFTypeID CMBlockBufferGetTypeID(void)
{
    return BlockBufferID();
}

OSStatus CMBlockBufferCreateWithMemoryBlock(CFAllocatorRef structureAllocator, void *memoryBlock, size_t blockLength,
                                            CFAllocatorRef blockAllocator, const CMBlockBufferCustomBlockSource *customBlockSource,
                                            size_t offsetToData, size_t dataLength, CMBlockBufferFlags flags,
                                            CMBlockBufferRef *blockBufferOut)
{
    (void)flags;
    if (blockBufferOut == NULL)
        return kCMBlockBufferBadPointerParameterErr;
    *blockBufferOut = NULL;
    if (blockLength == 0 || offsetToData > blockLength || dataLength > blockLength - offsetToData)
        return offsetToData > blockLength ? kCMBlockBufferBadOffsetParameterErr : kCMBlockBufferBadLengthParameterErr;
    if (customBlockSource && customBlockSource->version != 0)
        return kCMBlockBufferBadCustomBlockSourceErr;

    struct OpaqueCMBlockBuffer *b = createInstance(structureAllocator, BlockBufferID(), sizeof(*b));
    if (b == NULL)
        return kCMBlockBufferStructureAllocationFailedErr;
    b->blockLength = blockLength;
    b->offset = offsetToData;
    b->length = dataLength;
    if (customBlockSource) {
        b->source = *customBlockSource;
        b->hasSource = true;
    } else {
        // NULL means the default allocator, kCFAllocatorNull that the caller keeps the memory
        CFAllocatorRef a = blockAllocator ? blockAllocator : CFAllocatorGetDefault();
        b->blockAllocator = a == kCFAllocatorNull ? NULL : (CFAllocatorRef)CFRetain(a);
    }
    if (memoryBlock == NULL) {
        memoryBlock = b->hasSource && b->source.AllocateBlock ? b->source.AllocateBlock(b->source.refCon, blockLength)
                    : b->blockAllocator ? CFAllocatorAllocate(b->blockAllocator, blockLength, 0) : NULL;
        if (memoryBlock == NULL) {
            b->hasSource = false;
            CFRelease(b);
            return kCMBlockBufferBlockAllocationFailedErr;
        }
    }
    b->block = memoryBlock;
    *blockBufferOut = b;
    return kCMBlockBufferNoErr;
}

OSStatus CMBlockBufferCopyDataBytes(CMBlockBufferRef b, size_t offsetToData, size_t dataLength, void *destination)
{
    if (!isA(b, BlockBufferID()) || destination == NULL)
        return kCMBlockBufferBadPointerParameterErr;
    if (offsetToData > b->length || dataLength > b->length - offsetToData)
        return kCMBlockBufferBadLengthParameterErr;
    memcpy(destination, b->block + b->offset + offsetToData, dataLength);
    return kCMBlockBufferNoErr;
}

OSStatus CMBlockBufferGetDataPointer(CMBlockBufferRef b, size_t offset, size_t *lengthAtOffsetOut, size_t *totalLengthOut,
                                     char **dataPointerOut)
{
    if (!isA(b, BlockBufferID()))
        return kCMBlockBufferBadPointerParameterErr;
    if (offset > b->length)
        return kCMBlockBufferBadOffsetParameterErr;
    if (lengthAtOffsetOut)
        *lengthAtOffsetOut = b->length - offset;
    if (totalLengthOut)
        *totalLengthOut = b->length;
    if (dataPointerOut)
        *dataPointerOut = (char *)b->block + b->offset + offset;
    return kCMBlockBufferNoErr;
}

size_t CMBlockBufferGetDataLength(CMBlockBufferRef b)
{
    return isA(b, BlockBufferID()) ? b->length : 0;
}

// format descriptions: media type, codec and the extension dictionary decoders configure from
struct opaqueCMFormatDescription {
    CFRuntimeBase base;
    CMMediaType mediaType;
    FourCharCode subType;
    CMVideoDimensions dimensions;
    CFDictionaryRef extensions;
};

static void formatFinalize(CFTypeRef cf)
{
    struct opaqueCMFormatDescription *f = (struct opaqueCMFormatDescription *)cf;
    if (f->extensions)
        CFRelease(f->extensions);
}

DEFINE_CLASS(Format, "CMFormatDescription", formatFinalize)

CFTypeID CMFormatDescriptionGetTypeID(void)
{
    return FormatID();
}

CMMediaType CMFormatDescriptionGetMediaType(CMFormatDescriptionRef desc)
{
    return isA(desc, FormatID()) ? desc->mediaType : 0;
}

FourCharCode CMFormatDescriptionGetMediaSubType(CMFormatDescriptionRef desc)
{
    return isA(desc, FormatID()) ? desc->subType : 0;
}

CFDictionaryRef CMFormatDescriptionGetExtensions(CMFormatDescriptionRef desc)
{
    return isA(desc, FormatID()) ? desc->extensions : NULL;
}

CFPropertyListRef CMFormatDescriptionGetExtension(CMFormatDescriptionRef desc, CFStringRef extensionKey)
{
    return isA(desc, FormatID()) && desc->extensions && extensionKey ? CFDictionaryGetValue(desc->extensions, extensionKey) : NULL;
}

OSStatus CMVideoFormatDescriptionCreate(CFAllocatorRef allocator, CMVideoCodecType codecType, int32_t width, int32_t height,
                                        CFDictionaryRef extensions, CMVideoFormatDescriptionRef *formatDescriptionOut)
{
    if (formatDescriptionOut == NULL || width < 0 || height < 0)
        return kCMFormatDescriptionError_InvalidParameter;
    struct opaqueCMFormatDescription *f = createInstance(allocator, FormatID(), sizeof(*f));
    if (f == NULL)
        return kCMFormatDescriptionError_AllocationFailed;
    f->mediaType = kCMMediaType_Video;
    f->subType = codecType;
    f->dimensions = (CMVideoDimensions){ width, height };
    f->extensions = extensions ? CFDictionaryCreateCopy(allocator, extensions) : NULL;
    *formatDescriptionOut = f;
    return noErr;
}

OSStatus CMVideoFormatDescriptionCreateForImageBuffer(CFAllocatorRef allocator, CVImageBufferRef imageBuffer,
                                                      CMVideoFormatDescriptionRef *formatDescriptionOut)
{
    if (imageBuffer == NULL || CFGetTypeID(imageBuffer) != CVPixelBufferGetTypeID())
        return kCMFormatDescriptionError_InvalidParameter;
    // the image's propagated attachments (color primaries, matrix) become the extensions
    CFDictionaryRef ext = CVBufferCopyAttachments(imageBuffer, kCVAttachmentMode_ShouldPropagate);
    OSStatus err = CMVideoFormatDescriptionCreate(allocator, CVPixelBufferGetPixelFormatType(imageBuffer),
                                                  (int32_t)CVPixelBufferGetWidth(imageBuffer),
                                                  (int32_t)CVPixelBufferGetHeight(imageBuffer), ext, formatDescriptionOut);
    if (ext)
        CFRelease(ext);
    return err;
}

CMVideoDimensions CMVideoFormatDescriptionGetDimensions(CMVideoFormatDescriptionRef desc)
{
    return isA(desc, FormatID()) ? desc->dimensions : (CMVideoDimensions){ 0, 0 };
}

static Boolean apertureNumber(CFDictionaryRef aperture, CFStringRef key, double *value)
{
    CFTypeRef number = CFDictionaryGetValue(aperture, key);
    return number && CFGetTypeID(number) == CFNumberGetTypeID() &&
           CFNumberGetValue(number, kCFNumberDoubleType, value);
}

CGRect CMVideoFormatDescriptionGetCleanAperture(CMVideoFormatDescriptionRef desc, Boolean originIsAtTopLeft)
{
    CMVideoDimensions dimensions = CMVideoFormatDescriptionGetDimensions(desc);
    CGRect full = { { 0, 0 }, { dimensions.width, dimensions.height } };
    CFDictionaryRef aperture = CMFormatDescriptionGetExtension(desc, CFSTR("CleanAperture"));
    if (!aperture)
        aperture = CMFormatDescriptionGetExtension(desc, CFSTR("CVCleanAperture"));
    double width, height, horizontal = 0, vertical = 0;
    if (!aperture || CFGetTypeID(aperture) != CFDictionaryGetTypeID() ||
        !apertureNumber(aperture, CFSTR("Width"), &width) ||
        !apertureNumber(aperture, CFSTR("Height"), &height) || !(width > 0 && height > 0))
        return full;
    apertureNumber(aperture, CFSTR("HorizontalOffset"), &horizontal);
    apertureNumber(aperture, CFSTR("VerticalOffset"), &vertical);
    return (CGRect){ { (dimensions.width - width) / 2 + horizontal,
                       (dimensions.height - height) / 2 + (originIsAtTopLeft ? vertical : -vertical) },
                     { width, height } };
}

// the pixel aspect ratio only ever changes the width
CGSize CMVideoFormatDescriptionGetPresentationDimensions(CMVideoFormatDescriptionRef desc, Boolean usePixelAspectRatio,
                                                         Boolean useCleanAperture)
{
    CMVideoDimensions dimensions = CMVideoFormatDescriptionGetDimensions(desc);
    CGSize size = { dimensions.width, dimensions.height };
    CFDictionaryRef ratio = CMFormatDescriptionGetExtension(desc, CFSTR("CVPixelAspectRatio"));
    double horizontal, vertical;

    if (!ratio)
        ratio = CMFormatDescriptionGetExtension(desc, CFSTR("CVImageBufferPixelAspectRatio"));
    if (useCleanAperture)
        size = CMVideoFormatDescriptionGetCleanAperture(desc, true).size;
    if (usePixelAspectRatio && ratio && CFGetTypeID(ratio) == CFDictionaryGetTypeID() &&
        apertureNumber(ratio, CFSTR("HorizontalSpacing"), &horizontal) &&
        apertureNumber(ratio, CFSTR("VerticalSpacing"), &vertical) && horizontal > 0 && vertical > 0)
        size.width *= horizontal / vertical;
    return size;
}

// the avcC record: version, profile, compat, level, length size, then counted SPS and PPS arrays
OSStatus CMVideoFormatDescriptionGetH264ParameterSetAtIndex(CMFormatDescriptionRef desc, size_t index, const uint8_t **pointerOut,
                                                            size_t *sizeOut, size_t *countOut, int *headerLengthOut)
{
    CFDictionaryRef atoms = CMFormatDescriptionGetExtension(desc, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    CFDataRef avcC = atoms && CFGetTypeID(atoms) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(atoms, CFSTR("avcC")) : NULL;

    if (!isA(desc, FormatID()))
        return kCMFormatDescriptionError_InvalidParameter;
    if (desc->subType != kCMVideoCodecType_H264 || avcC == NULL || CFGetTypeID(avcC) != CFDataGetTypeID())
        return kCMFormatDescriptionError_ValueNotAvailable;

    const uint8_t *p = CFDataGetBytePtr(avcC), *end = p + CFDataGetLength(avcC);
    if (end - p < 7)
        return kCMFormatDescriptionError_ValueNotAvailable;
    int lengthSize = (p[4] & 3) + 1;
    const uint8_t *found = NULL;
    size_t foundSize = 0, count = 0;

    p += 5;
    for (int kind = 0; kind < 2 && p < end; kind++) {
        unsigned n = kind == 0 ? (*p++ & 0x1f) : *p++;
        for (unsigned i = 0; i < n; i++) {
            if (end - p < 2)
                return kCMFormatDescriptionError_ValueNotAvailable;
            size_t size = (size_t)p[0] << 8 | p[1];
            p += 2;
            if ((size_t)(end - p) < size)
                return kCMFormatDescriptionError_ValueNotAvailable;
            if (count == index) {
                found = p;
                foundSize = size;
            }
            count++;
            p += size;
        }
    }
    if (countOut)
        *countOut = count;
    if (headerLengthOut)
        *headerLengthOut = lengthSize;
    if (pointerOut == NULL && sizeOut == NULL)
        return noErr;
    if (found == NULL)
        return kCMFormatDescriptionError_InvalidParameter;
    if (pointerOut)
        *pointerOut = found;
    if (sizeOut)
        *sizeOut = foundSize;
    return noErr;
}

// sample buffers hold either a block of samples or one decoded image
struct opaqueCMSampleBuffer {
    CFRuntimeBase base;
    pthread_mutex_t lock;
    CMBlockBufferRef data;
    CVImageBufferRef image;
    CMFormatDescriptionRef format;
    Boolean dataReady, invalid;
    CMSampleBufferMakeDataReadyCallback makeReady;
    void *makeReadyRefcon;
    CMItemCount numSamples, numTimings, numSizes;
    CMSampleTimingInfo *timings;
    size_t *sizes;
    CFMutableArrayRef sampleAttachments;
    CFMutableDictionaryRef attachments[2];
};

static void sampleBufferFinalize(CFTypeRef cf)
{
    struct opaqueCMSampleBuffer *s = (struct opaqueCMSampleBuffer *)cf;
    CFTypeRef refs[] = { s->data, s->image, s->format, s->sampleAttachments, s->attachments[0], s->attachments[1] };

    for (size_t i = 0; i < sizeof(refs) / sizeof(refs[0]); i++) {
        if (refs[i])
            CFRelease(refs[i]);
    }
    free(s->timings);
    free(s->sizes);
    pthread_mutex_destroy(&s->lock);
}

DEFINE_CLASS(SampleBuffer, "CMSampleBuffer", sampleBufferFinalize)

CFTypeID CMSampleBufferGetTypeID(void)
{
    return SampleBufferID();
}

static struct opaqueCMSampleBuffer *createSampleBuffer(CFAllocatorRef allocator)
{
    struct opaqueCMSampleBuffer *s = createInstance(allocator, SampleBufferID(), sizeof(*s));
    if (s == NULL)
        return NULL;
    pthread_mutex_init(&s->lock, NULL);
    for (int i = 0; i < 2; i++)
        s->attachments[i] = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    return s;
}

OSStatus CMSampleBufferCreate(CFAllocatorRef allocator, CMBlockBufferRef dataBuffer, Boolean dataReady,
                              CMSampleBufferMakeDataReadyCallback makeDataReadyCallback, void *makeDataReadyRefcon,
                              CMFormatDescriptionRef formatDescription, CMItemCount numSamples, CMItemCount numSampleTimingEntries,
                              const CMSampleTimingInfo *sampleTimingArray, CMItemCount numSampleSizeEntries,
                              const size_t *sampleSizeArray, CMSampleBufferRef *sampleBufferOut)
{
    if (sampleBufferOut == NULL)
        return kCMSampleBufferError_RequiredParameterMissing;
    *sampleBufferOut = NULL;
    if (numSamples < 0 || numSampleTimingEntries < 0 || numSampleSizeEntries < 0 ||
        (numSampleTimingEntries > 1 && numSampleTimingEntries != numSamples) ||
        (numSampleSizeEntries > 1 && numSampleSizeEntries != numSamples) ||
        (numSampleTimingEntries && sampleTimingArray == NULL) || (numSampleSizeEntries && sampleSizeArray == NULL))
        return kCMSampleBufferError_InvalidEntryCount;
    if (numSamples > 0 && dataBuffer == NULL && dataReady)
        return kCMSampleBufferError_RequiredParameterMissing;

    struct opaqueCMSampleBuffer *s = createSampleBuffer(allocator);
    if (s == NULL)
        return kCMSampleBufferError_AllocationFailed;
    s->data = dataBuffer ? (CMBlockBufferRef)CFRetain(dataBuffer) : NULL;
    s->format = formatDescription ? (CMFormatDescriptionRef)CFRetain(formatDescription) : NULL;
    s->dataReady = dataReady;
    s->makeReady = makeDataReadyCallback;
    s->makeReadyRefcon = makeDataReadyRefcon;
    s->numSamples = numSamples;
    if (numSampleTimingEntries) {
        s->timings = malloc(sizeof(*s->timings) * numSampleTimingEntries);
        memcpy(s->timings, sampleTimingArray, sizeof(*s->timings) * numSampleTimingEntries);
        s->numTimings = numSampleTimingEntries;
    }
    if (numSampleSizeEntries) {
        s->sizes = malloc(sizeof(*s->sizes) * numSampleSizeEntries);
        memcpy(s->sizes, sampleSizeArray, sizeof(*s->sizes) * numSampleSizeEntries);
        s->numSizes = numSampleSizeEntries;
    }
    *sampleBufferOut = s;
    return noErr;
}

OSStatus CMSampleBufferCreateReady(CFAllocatorRef allocator, CMBlockBufferRef dataBuffer,
                                   CMFormatDescriptionRef formatDescription, CMItemCount numSamples,
                                   CMItemCount numSampleTimingEntries, const CMSampleTimingInfo *sampleTimingArray,
                                   CMItemCount numSampleSizeEntries, const size_t *sampleSizeArray,
                                   CMSampleBufferRef *sampleBufferOut)
{
    return CMSampleBufferCreate(allocator, dataBuffer, true, NULL, NULL, formatDescription, numSamples,
                                numSampleTimingEntries, sampleTimingArray, numSampleSizeEntries, sampleSizeArray, sampleBufferOut);
}

OSStatus CMSampleBufferCreateForImageBuffer(CFAllocatorRef allocator, CVImageBufferRef imageBuffer, Boolean dataReady,
                                            CMSampleBufferMakeDataReadyCallback makeDataReadyCallback, void *makeDataReadyRefcon,
                                            CMVideoFormatDescriptionRef formatDescription, const CMSampleTimingInfo *sampleTiming,
                                            CMSampleBufferRef *sampleBufferOut)
{
    if (sampleBufferOut == NULL || imageBuffer == NULL || formatDescription == NULL || sampleTiming == NULL)
        return kCMSampleBufferError_RequiredParameterMissing;
    OSStatus err = CMSampleBufferCreate(allocator, NULL, false, makeDataReadyCallback, makeDataReadyRefcon, formatDescription,
                                        1, 1, sampleTiming, 0, NULL, sampleBufferOut);
    if (err == noErr) {
        (*sampleBufferOut)->image = (CVImageBufferRef)CFRetain(imageBuffer);
        (*sampleBufferOut)->dataReady = dataReady;
    }
    return err;
}

OSStatus CMSampleBufferCreateReadyWithImageBuffer(CFAllocatorRef allocator, CVImageBufferRef imageBuffer,
                                                  CMVideoFormatDescriptionRef formatDescription, const CMSampleTimingInfo *sampleTiming,
                                                  CMSampleBufferRef *sampleBufferOut)
{
    return CMSampleBufferCreateForImageBuffer(allocator, imageBuffer, true, NULL, NULL, formatDescription, sampleTiming,
                                              sampleBufferOut);
}

Boolean CMSampleBufferIsValid(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) && !s->invalid;
}

Boolean CMSampleBufferDataIsReady(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) && s->dataReady;
}

OSStatus CMSampleBufferMakeDataReady(CMSampleBufferRef s)
{
    if (!isA(s, SampleBufferID()))
        return kCMSampleBufferError_RequiredParameterMissing;
    if (s->dataReady)
        return noErr;
    if (s->makeReady == NULL)
        return kCMSampleBufferError_InvalidSampleData;
    OSStatus err = s->makeReady(s, s->makeReadyRefcon);
    if (err == noErr)
        s->dataReady = true;
    return err;
}

CMBlockBufferRef CMSampleBufferGetDataBuffer(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) ? s->data : NULL;
}

CVImageBufferRef CMSampleBufferGetImageBuffer(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) ? s->image : NULL;
}

CMFormatDescriptionRef CMSampleBufferGetFormatDescription(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) ? s->format : NULL;
}

CMItemCount CMSampleBufferGetNumSamples(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) ? s->numSamples : 0;
}

size_t CMSampleBufferGetSampleSize(CMSampleBufferRef s, CMItemIndex index)
{
    if (!isA(s, SampleBufferID()) || index < 0 || index >= s->numSamples || s->numSizes == 0)
        return 0;
    return s->sizes[s->numSizes == 1 ? 0 : index];
}

size_t CMSampleBufferGetTotalSampleSize(CMSampleBufferRef s)
{
    if (!isA(s, SampleBufferID()) || s->numSizes == 0)
        return 0;
    if (s->numSizes == 1)
        return s->sizes[0] * (size_t)s->numSamples;
    size_t total = 0;
    for (CMItemCount i = 0; i < s->numSizes; i++)
        total += s->sizes[i];
    return total;
}

OSStatus CMSampleBufferGetSampleTimingInfo(CMSampleBufferRef s, CMItemIndex index, CMSampleTimingInfo *out)
{
    if (!isA(s, SampleBufferID()) || out == NULL)
        return kCMSampleBufferError_RequiredParameterMissing;
    if (s->numTimings == 0)
        return kCMSampleBufferError_BufferHasNoSampleTimingInfo;
    if (index < 0 || index >= s->numSamples)
        return kCMSampleBufferError_InvalidEntryCount;
    if (s->numTimings == 1) {
        // one entry stands for every sample, each a duration further on
        *out = s->timings[0];
        if (index && CMTIME_IS_NUMERIC(out->duration)) {
            CMTime step = CMTimeMultiply(out->duration, (int32_t)index);
            out->presentationTimeStamp = CMTimeAdd(out->presentationTimeStamp, step);
            if (CMTIME_IS_VALID(out->decodeTimeStamp))
                out->decodeTimeStamp = CMTimeAdd(out->decodeTimeStamp, step);
        }
        return noErr;
    }
    *out = s->timings[index];
    return noErr;
}

CMTime CMSampleBufferGetPresentationTimeStamp(CMSampleBufferRef s)
{
    if (!isA(s, SampleBufferID()) || s->numTimings == 0)
        return kCMTimeInvalid;
    CMTime earliest = s->timings[0].presentationTimeStamp;
    for (CMItemCount i = 1; i < s->numTimings; i++) {
        if (CMTimeCompare(s->timings[i].presentationTimeStamp, earliest) < 0)
            earliest = s->timings[i].presentationTimeStamp;
    }
    return earliest;
}

CMTime CMSampleBufferGetDecodeTimeStamp(CMSampleBufferRef s)
{
    return isA(s, SampleBufferID()) && s->numTimings ? s->timings[0].decodeTimeStamp : kCMTimeInvalid;
}

CMTime CMSampleBufferGetDuration(CMSampleBufferRef s)
{
    if (!isA(s, SampleBufferID()) || s->numTimings == 0)
        return kCMTimeInvalid;
    if (s->numTimings == 1)
        return CMTimeMultiply(s->timings[0].duration, (int32_t)(s->numSamples ? s->numSamples : 1));
    CMTime total = kCMTimeZero;
    for (CMItemCount i = 0; i < s->numTimings; i++)
        total = CMTimeAdd(total, s->timings[i].duration);
    return total;
}

// there is no trimming or speed change, so output times are the sample times
CMTime CMSampleBufferGetOutputPresentationTimeStamp(CMSampleBufferRef s)
{
    return CMSampleBufferGetPresentationTimeStamp(s);
}

CMTime CMSampleBufferGetOutputDuration(CMSampleBufferRef s)
{
    return CMSampleBufferGetDuration(s);
}

CFArrayRef CMSampleBufferGetSampleAttachmentsArray(CMSampleBufferRef s, Boolean createIfNecessary)
{
    if (!isA(s, SampleBufferID()))
        return NULL;
    pthread_mutex_lock(&s->lock);
    if (s->sampleAttachments == NULL && createIfNecessary) {
        CMItemCount n = s->numSamples ? s->numSamples : 1;
        s->sampleAttachments = CFArrayCreateMutable(NULL, n, &kCFTypeArrayCallBacks);
        for (CMItemCount i = 0; i < n; i++) {
            CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            CFArrayAppendValue(s->sampleAttachments, d);
            CFRelease(d);
        }
    }
    pthread_mutex_unlock(&s->lock);
    return s->sampleAttachments;
}

// attachments on sample buffers here, on pixel buffers through CoreVideo
void CMSetAttachment(CMAttachmentBearerRef target, CFStringRef key, CFTypeRef value, CMAttachmentMode mode)
{
    if (target == NULL || key == NULL || value == NULL || mode > kCMAttachmentMode_ShouldPropagate)
        return;
    if (CFGetTypeID(target) == CVPixelBufferGetTypeID()) {
        CVBufferSetAttachment((CVBufferRef)target, key, value, mode);
        return;
    }
    if (!isA(target, SampleBufferID()))
        return;
    struct opaqueCMSampleBuffer *s = (struct opaqueCMSampleBuffer *)target;
    pthread_mutex_lock(&s->lock);
    CFDictionaryRemoveValue(s->attachments[!mode], key);
    CFDictionarySetValue(s->attachments[mode], key, value);
    pthread_mutex_unlock(&s->lock);
}

CFTypeRef CMGetAttachment(CMAttachmentBearerRef target, CFStringRef key, CMAttachmentMode *modeOut)
{
    if (target == NULL || key == NULL)
        return NULL;
    if (CFGetTypeID(target) == CVPixelBufferGetTypeID())
        return CVBufferGetAttachment((CVBufferRef)target, key, modeOut);
    if (!isA(target, SampleBufferID()))
        return NULL;
    struct opaqueCMSampleBuffer *s = (struct opaqueCMSampleBuffer *)target;
    CFTypeRef value = NULL;
    pthread_mutex_lock(&s->lock);
    for (CMAttachmentMode m = 0; m <= kCMAttachmentMode_ShouldPropagate && value == NULL; m++) {
        value = CFDictionaryGetValue(s->attachments[m], key);
        if (value && modeOut)
            *modeOut = m;
    }
    pthread_mutex_unlock(&s->lock);
    return value;
}

void CMRemoveAttachment(CMAttachmentBearerRef target, CFStringRef key)
{
    if (target == NULL || key == NULL)
        return;
    if (CFGetTypeID(target) == CVPixelBufferGetTypeID()) {
        CVBufferRemoveAttachment((CVBufferRef)target, key);
        return;
    }
    if (!isA(target, SampleBufferID()))
        return;
    struct opaqueCMSampleBuffer *s = (struct opaqueCMSampleBuffer *)target;
    pthread_mutex_lock(&s->lock);
    CFDictionaryRemoveValue(s->attachments[0], key);
    CFDictionaryRemoveValue(s->attachments[1], key);
    pthread_mutex_unlock(&s->lock);
}

CFDictionaryRef CMCopyDictionaryOfAttachments(CFAllocatorRef allocator, CMAttachmentBearerRef target, CMAttachmentMode mode)
{
    if (target == NULL || mode > kCMAttachmentMode_ShouldPropagate)
        return NULL;
    if (CFGetTypeID(target) == CVPixelBufferGetTypeID())
        return CVBufferCopyAttachments((CVBufferRef)target, mode);
    if (!isA(target, SampleBufferID()))
        return NULL;
    struct opaqueCMSampleBuffer *s = (struct opaqueCMSampleBuffer *)target;
    pthread_mutex_lock(&s->lock);
    CFDictionaryRef copy = CFDictionaryGetCount(s->attachments[mode]) ? CFDictionaryCreateCopy(allocator, s->attachments[mode]) : NULL;
    pthread_mutex_unlock(&s->lock);
    return copy;
}

// the host time clock is mach_absolute_time in nanoseconds
struct OpaqueCMClock {
    CFRuntimeBase base;
};

DEFINE_CLASS(Clock, "CMClock", NULL)

static mach_timebase_info_data_t timebaseInfo(void)
{
    static mach_timebase_info_data_t info;
    if (info.denom == 0)
        mach_timebase_info(&info);
    return info;
}

static CMClockRef sHostClock;

static void createHostClock(void)
{
    sHostClock = createInstance(NULL, ClockID(), sizeof(struct OpaqueCMClock));
}

CMClockRef CMClockGetHostTimeClock(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, createHostClock);
    return sHostClock;
}

CMTime CMClockMakeHostTimeFromSystemUnits(uint64_t hostTime)
{
    mach_timebase_info_data_t tb = timebaseInfo();
    __int128 ns = (__int128)hostTime * tb.numer / tb.denom;
    return CMTimeMake((int64_t)ns, 1000000000);
}

uint64_t CMClockConvertHostTimeToSystemUnits(CMTime hostTime)
{
    mach_timebase_info_data_t tb = timebaseInfo();
    CMTime ns = CMTimeConvertScale(hostTime, 1000000000, kCMTimeRoundingMethod_Default);
    if (!CMTIME_IS_NUMERIC(ns) || ns.value < 0)
        return 0;
    return (uint64_t)((__int128)ns.value * tb.denom / tb.numer);
}

CMTime CMClockGetTime(CMClockRef clock)
{
    if (!isA(clock, ClockID()))
        return kCMTimeInvalid;
    return CMClockMakeHostTimeFromSystemUnits(mach_absolute_time());
}

// a timebase runs at a rate against its clock from an anchor
struct OpaqueCMTimebase {
    CFRuntimeBase base;
    pthread_mutex_t lock;
    CMClockRef clock;
    double rate;
    CMTime anchorTime, anchorClock;
};

static void timebaseFinalize(CFTypeRef cf)
{
    struct OpaqueCMTimebase *t = (struct OpaqueCMTimebase *)cf;
    CFRelease(t->clock);
    pthread_mutex_destroy(&t->lock);
}

DEFINE_CLASS(Timebase, "CMTimebase", timebaseFinalize)

OSStatus CMTimebaseCreateWithSourceClock(CFAllocatorRef allocator, CMClockRef sourceClock, CMTimebaseRef *timebaseOut)
{
    if (timebaseOut == NULL || !isA(sourceClock, ClockID()))
        return kCMTimebaseError_InvalidParameter;
    struct OpaqueCMTimebase *t = createInstance(allocator, TimebaseID(), sizeof(*t));
    if (t == NULL)
        return kCMTimebaseError_InvalidParameter;
    pthread_mutex_init(&t->lock, NULL);
    t->clock = (CMClockRef)CFRetain(sourceClock);
    t->rate = 0;
    t->anchorTime = kCMTimeZero;
    t->anchorClock = CMClockGetTime(sourceClock);
    *timebaseOut = t;
    return noErr;
}

OSStatus CMTimebaseCreateWithMasterClock(CFAllocatorRef allocator, CMClockRef masterClock, CMTimebaseRef *timebaseOut)
{
    return CMTimebaseCreateWithSourceClock(allocator, masterClock, timebaseOut);
}

static CMTime timeLocked(struct OpaqueCMTimebase *t)
{
    if (t->rate == 0)
        return t->anchorTime;
    CMTime elapsed = CMTimeSubtract(CMClockGetTime(t->clock), t->anchorClock);
    return CMTimeAdd(t->anchorTime, CMTimeMultiplyByFloat64(elapsed, t->rate));
}

CMTime CMTimebaseGetTime(CMTimebaseRef t)
{
    if (!isA(t, TimebaseID()))
        return kCMTimeInvalid;
    pthread_mutex_lock(&t->lock);
    CMTime now = timeLocked(t);
    pthread_mutex_unlock(&t->lock);
    return now;
}

OSStatus CMTimebaseSetTime(CMTimebaseRef t, CMTime time)
{
    if (!isA(t, TimebaseID()) || !CMTIME_IS_NUMERIC(time))
        return kCMTimebaseError_InvalidParameter;
    pthread_mutex_lock(&t->lock);
    t->anchorTime = time;
    t->anchorClock = CMClockGetTime(t->clock);
    pthread_mutex_unlock(&t->lock);
    return noErr;
}

OSStatus CMTimebaseSetRate(CMTimebaseRef t, double rate)
{
    if (!isA(t, TimebaseID()))
        return kCMTimebaseError_InvalidParameter;
    pthread_mutex_lock(&t->lock);
    t->anchorTime = timeLocked(t);
    t->anchorClock = CMClockGetTime(t->clock);
    t->rate = rate;
    pthread_mutex_unlock(&t->lock);
    return noErr;
}

double CMTimebaseGetRate(CMTimebaseRef t)
{
    return isA(t, TimebaseID()) ? t->rate : 0;
}

// format description keys and values, the same strings CoreVideo's image buffer attachments use
const CFStringRef kCMFormatDescriptionExtension_FormatName = CFSTR("FormatName");
const CFStringRef kCMFormatDescriptionExtension_Depth = CFSTR("Depth");
const CFStringRef kCMFormatDescriptionExtension_ContentLightLevelInfo = CFSTR("ContentLightLevelInfo");
const CFStringRef kCMFormatDescriptionExtension_MasteringDisplayColorVolume = CFSTR("MasteringDisplayColorVolume");
const CFStringRef kCMFormatDescriptionColorPrimaries_DCI_P3 = CFSTR("DCI_P3");
const CFStringRef kCMFormatDescriptionColorPrimaries_P3_D65 = CFSTR("P3_D65");
const CFStringRef kCMFormatDescriptionColorPrimaries_ITU_R_2020 = CFSTR("ITU_R_2020");
const CFStringRef kCMFormatDescriptionTransferFunction_ITU_R_2020 = CFSTR("ITU_R_2020");
const CFStringRef kCMFormatDescriptionTransferFunction_ITU_R_2100_HLG = CFSTR("ITU_R_2100_HLG");
const CFStringRef kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ = CFSTR("SMPTE_ST_2084_PQ");
const CFStringRef kCMFormatDescriptionTransferFunction_SMPTE_ST_428_1 = CFSTR("SMPTE_ST_428_1");
const CFStringRef kCMFormatDescriptionTransferFunction_Linear = CFSTR("Linear");
const CFStringRef kCMFormatDescriptionTransferFunction_sRGB = CFSTR("IEC_sRGB");
const CFStringRef kCMFormatDescriptionYCbCrMatrix_ITU_R_2020 = CFSTR("ITU_R_2020");
const CFStringRef kCMSampleBufferAttachmentKey_ResetDecoderBeforeDecoding = CFSTR("ResetDecoderBeforeDecoding");

OSStatus CMBlockBufferCreateEmpty(CFAllocatorRef structureAllocator, uint32_t subBlockCapacity, CMBlockBufferFlags flags,
                                  CMBlockBufferRef *blockBufferOut)
{
    if (blockBufferOut == NULL)
        return kCMBlockBufferBadPointerParameterErr;
    struct OpaqueCMBlockBuffer *b = createInstance(structureAllocator, BlockBufferID(), sizeof(*b));
    if (b == NULL)
        return kCMBlockBufferStructureAllocationFailedErr;
    *blockBufferOut = b;
    return kCMBlockBufferNoErr;
}

// appending copies everything into one new block from the default allocator, the buffer stays contiguous
OSStatus CMBlockBufferAppendMemoryBlock(CMBlockBufferRef buf, void *memoryBlock, size_t blockLength, CFAllocatorRef blockAllocator,
                                        const CMBlockBufferCustomBlockSource *customBlockSource, size_t offsetToData,
                                        size_t dataLength, CMBlockBufferFlags flags)
{
    struct OpaqueCMBlockBuffer *b = (struct OpaqueCMBlockBuffer *)buf;
    CFAllocatorRef def = CFAllocatorGetDefault();

    if (!isA(buf, BlockBufferID()))
        return kCMBlockBufferBadPointerParameterErr;
    if (offsetToData > blockLength || dataLength > blockLength - offsetToData)
        return kCMBlockBufferBadLengthParameterErr;
    uint8_t *block = CFAllocatorAllocate(def, b->length + dataLength ? b->length + dataLength : 1, 0);
    if (block == NULL)
        return kCMBlockBufferBlockAllocationFailedErr;
    if (b->length)
        memcpy(block, b->block + b->offset, b->length);
    if (memoryBlock) {
        memcpy(block + b->length, (uint8_t *)memoryBlock + offsetToData, dataLength);
        if (customBlockSource && customBlockSource->FreeBlock)
            customBlockSource->FreeBlock(customBlockSource->refCon, memoryBlock, blockLength);
        else if (!customBlockSource && blockAllocator != kCFAllocatorNull)
            CFAllocatorDeallocate(blockAllocator ? blockAllocator : def, memoryBlock);
    } else {
        memset(block + b->length, 0, dataLength);
    }
    size_t length = b->length + dataLength;
    blockBufferFinalize(b);
    b->block = block;
    b->blockLength = length ? length : 1;
    b->offset = 0;
    b->length = length;
    b->hasSource = false;
    b->blockAllocator = (CFAllocatorRef)CFRetain(def);
    return kCMBlockBufferNoErr;
}

// blocks are allocated when appended
OSStatus CMBlockBufferAssureBlockMemory(CMBlockBufferRef b)
{
    return isA(b, BlockBufferID()) ? kCMBlockBufferNoErr : kCMBlockBufferBadPointerParameterErr;
}

Boolean CMBlockBufferIsRangeContiguous(CMBlockBufferRef b, size_t offset, size_t length)
{
    return isA(b, BlockBufferID()) && offset <= b->length;
}

OSStatus CMBlockBufferReplaceDataBytes(const void *sourceBytes, CMBlockBufferRef b, size_t offsetIntoDestination, size_t dataLength)
{
    if (!isA(b, BlockBufferID()) || sourceBytes == NULL)
        return kCMBlockBufferBadPointerParameterErr;
    if (offsetIntoDestination > b->length || dataLength > b->length - offsetIntoDestination)
        return kCMBlockBufferBadLengthParameterErr;
    memcpy(b->block + b->offset + offsetIntoDestination, sourceBytes, dataLength);
    return kCMBlockBufferNoErr;
}

OSStatus CMBlockBufferCreateContiguous(CFAllocatorRef structureAllocator, CMBlockBufferRef source, CFAllocatorRef blockAllocator,
                                       const CMBlockBufferCustomBlockSource *customBlockSource, size_t offsetToData,
                                       size_t dataLength, CMBlockBufferFlags flags, CMBlockBufferRef *blockBufferOut)
{
    if (!isA(source, BlockBufferID()) || blockBufferOut == NULL)
        return kCMBlockBufferBadPointerParameterErr;
    if (dataLength == 0)
        dataLength = source->length > offsetToData ? source->length - offsetToData : 0;
    if (offsetToData > source->length || dataLength > source->length - offsetToData)
        return kCMBlockBufferBadLengthParameterErr;
    OSStatus err = CMBlockBufferCreateEmpty(structureAllocator, 0, flags, blockBufferOut);
    if (err == kCMBlockBufferNoErr && dataLength)
        err = CMBlockBufferAppendMemoryBlock(*blockBufferOut, NULL, dataLength, kCFAllocatorDefault, NULL, 0, dataLength, 0);
    if (err == kCMBlockBufferNoErr && dataLength)
        memcpy((*blockBufferOut)->block, source->block + source->offset + offsetToData, dataLength);
    return err;
}

// an audio description keeps its stream description in a private extension: the 40-byte AudioStreamBasicDescription,
// a Float64 sample rate then the UInt32 format ID and seven more UInt32 fields
typedef struct { double mSampleRate; uint32_t mFormatID, fields[7]; } StreamDescription;
static const CFStringRef kAudioStreamDescriptionExtension = CFSTR("org.puredarwin.AudioStreamBasicDescription");

OSStatus CMAudioFormatDescriptionCreate(CFAllocatorRef allocator, const StreamDescription *asbd, size_t layoutSize,
                                        const void *layout, size_t magicCookieSize, const void *magicCookie,
                                        CFDictionaryRef extensions, CMAudioFormatDescriptionRef *formatDescriptionOut)
{
    if (asbd == NULL || formatDescriptionOut == NULL)
        return kCMFormatDescriptionError_InvalidParameter;
    struct opaqueCMFormatDescription *f = createInstance(allocator, FormatID(), sizeof(*f));
    if (f == NULL)
        return kCMFormatDescriptionError_AllocationFailed;
    CFMutableDictionaryRef ext = extensions ? CFDictionaryCreateMutableCopy(allocator, 0, extensions)
        : CFDictionaryCreateMutable(allocator, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDataRef d = CFDataCreate(allocator, (const UInt8 *)asbd, sizeof(*asbd));
    CFDictionarySetValue(ext, kAudioStreamDescriptionExtension, d);
    CFRelease(d);
    f->mediaType = kCMMediaType_Audio;
    f->subType = asbd->mFormatID;
    f->extensions = ext;
    *formatDescriptionOut = f;
    return noErr;
}

const StreamDescription *CMAudioFormatDescriptionGetStreamBasicDescription(CMAudioFormatDescriptionRef desc)
{
    CFDataRef d = CMFormatDescriptionGetExtension(desc, kAudioStreamDescriptionExtension);
    return d && CFGetTypeID(d) == CFDataGetTypeID() ? (const StreamDescription *)CFDataGetBytePtr(d) : NULL;
}

// CoreAudio's AudioBufferList, one buffer for each channel when the samples are not interleaved
typedef struct { uint32_t mNumberChannels, mDataByteSize; void *mData; } SampleAudioBuffer;
typedef struct { uint32_t mNumberBuffers; SampleAudioBuffer mBuffers[1]; } SampleAudioBufferList;

OSStatus CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(CMSampleBufferRef s, size_t *sizeNeededOut, SampleAudioBufferList *listOut,
                                                                 size_t listSize, CFAllocatorRef structureAllocator,
                                                                 CFAllocatorRef blockAllocator, uint32_t flags, CMBlockBufferRef *blockBufferOut)
{
    enum { kNonInterleaved = 1 << 5, kAlign16 = 1 };
    if (blockBufferOut)
        *blockBufferOut = NULL;
    if (!isA(s, SampleBufferID()))
        return kCMSampleBufferError_RequiredParameterMissing;
    const StreamDescription *stream = s->format ? CMAudioFormatDescriptionGetStreamBasicDescription(s->format) : NULL;
    if (stream == NULL)
        return kCMSampleBufferError_InvalidMediaTypeForOperation;
    uint32_t channels = stream->fields[4], buffers = stream->fields[0] & kNonInterleaved ? channels : 1;
    if (buffers == 0)
        return kCMSampleBufferError_InvalidMediaTypeForOperation;
    size_t needed = offsetof(SampleAudioBufferList, mBuffers) + buffers * sizeof(SampleAudioBuffer);
    if (sizeNeededOut)
        *sizeNeededOut = needed;
    if (listOut == NULL)
        return noErr;
    if (listSize < needed)
        return kCMSampleBufferError_ArrayTooSmall;
    // the list points into the block buffer, only the caller's reference keeps it
    if (blockBufferOut == NULL)
        return kCMSampleBufferError_RequiredParameterMissing;
    if (s->data == NULL)
        return kCMSampleBufferError_RequiredParameterMissing;

    CMBlockBufferRef block = (CMBlockBufferRef)CFRetain(s->data);
    char *bytes = NULL;
    size_t length = 0;
    OSStatus err = CMBlockBufferGetDataPointer(block, 0, NULL, &length, &bytes);
    if (err == noErr && (flags & kAlign16) && ((uintptr_t)bytes & 15) != 0) {
        CFRelease(block);
        block = NULL;
        err = CMBlockBufferCreateContiguous(structureAllocator, s->data, blockAllocator, NULL, 0, length, 1, &block);
        if (err == noErr)
            err = CMBlockBufferGetDataPointer(block, 0, NULL, &length, &bytes);
    }
    if (err != noErr) {
        if (block)
            CFRelease(block);
        return err;
    }
    size_t each = length / buffers;
    listOut->mNumberBuffers = buffers;
    for (uint32_t i = 0; i < buffers; i++)
        listOut->mBuffers[i] = (SampleAudioBuffer){ buffers > 1 ? 1 : channels, (uint32_t)each, bytes + i * each };
    *blockBufferOut = block;
    return noErr;
}

// the format list of a description, NULL as none of its formats can be decoded
const void *CMAudioFormatDescriptionGetRichestDecodableFormat(CMAudioFormatDescriptionRef desc)
{
    return NULL;
}

// SPS and PPS NAL units into an avcC record, the dimensions stay unparsed
OSStatus CMVideoFormatDescriptionCreateFromH264ParameterSets(CFAllocatorRef allocator, size_t count, const uint8_t *const *sets,
                                                             const size_t *sizes, int nalUnitHeaderLength,
                                                             CMFormatDescriptionRef *formatDescriptionOut)
{
    if (count < 2 || sets == NULL || sizes == NULL || formatDescriptionOut == NULL ||
        (nalUnitHeaderLength != 1 && nalUnitHeaderLength != 2 && nalUnitHeaderLength != 4))
        return kCMFormatDescriptionError_InvalidParameter;
    CFMutableDataRef avcC = CFDataCreateMutable(allocator, 0);
    const uint8_t *sps = NULL;
    for (size_t i = 0; i < count; i++)
        if (sizes[i] >= 4 && (sets[i][0] & 0x1f) == 7)
            sps = sets[i];
    if (sps == NULL) {
        CFRelease(avcC);
        return kCMFormatDescriptionError_InvalidParameter;
    }
    uint8_t head[5] = { 1, sps[1], sps[2], sps[3], (uint8_t)(0xfc | (nalUnitHeaderLength - 1)) };
    CFDataAppendBytes(avcC, head, 5);
    for (int kind = 7; kind <= 8; kind++) {
        uint8_t n = 0;
        for (size_t i = 0; i < count; i++)
            n += sizes[i] && (sets[i][0] & 0x1f) == kind;
        n = kind == 7 ? (uint8_t)(0xe0 | n) : n;
        CFDataAppendBytes(avcC, &n, 1);
        for (size_t i = 0; i < count; i++)
            if (sizes[i] && (sets[i][0] & 0x1f) == kind) {
                uint8_t len[2] = { (uint8_t)(sizes[i] >> 8), (uint8_t)sizes[i] };
                CFDataAppendBytes(avcC, len, 2);
                CFDataAppendBytes(avcC, sets[i], sizes[i]);
            }
    }
    const void *ak = CFSTR("avcC"), *av = avcC;
    CFDictionaryRef atoms = CFDictionaryCreate(allocator, &ak, &av, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *ek = kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, *ev = atoms;
    CFDictionaryRef ext = CFDictionaryCreate(allocator, &ek, &ev, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    OSStatus err = CMVideoFormatDescriptionCreate(allocator, kCMVideoCodecType_H264, 0, 0, ext, formatDescriptionOut);
    CFRelease(ext);
    CFRelease(atoms);
    CFRelease(avcC);
    return err;
}

// HEVC: the parameter sets as an hvcC atom (ISO/IEC 14496-15, HEVCDecoderConfigurationRecord), under
// the same extension key as avcC, so that a decoder gets them back with
// CMVideoFormatDescriptionGetHEVCParameterSetAtIndex as an mp4 demuxer would leave them

// the first bytes of a NAL unit's payload with the emulation prevention bytes (00 00 03) taken out
static size_t unescapeNal(const uint8_t *nal, size_t size, uint8_t *out, size_t want)
{
    size_t n = 0, zeros = 0;
    for (size_t i = 0; i < size && n < want; i++) {
        if (zeros >= 2 && nal[i] == 3) {
            zeros = 0;
            continue;
        }
        zeros = nal[i] == 0 ? zeros + 1 : 0;
        out[n++] = nal[i];
    }
    return n;
}

typedef struct {
    const uint8_t *p;
    size_t bits, at;
} BitReader;

static unsigned readBits(BitReader *b, unsigned n)
{
    unsigned v = 0;
    for (unsigned i = 0; i < n; i++, b->at++)
        v = v << 1 | (b->at < b->bits ? (b->p[b->at >> 3] >> (7 - (b->at & 7))) & 1 : 0);
    return v;
}

// exp-Golomb, ue(v). Past the end it reads zeros, which hevcSpsFormat catches with the bit count
static unsigned readUe(BitReader *b)
{
    unsigned zeros = 0;
    while (b->at < b->bits && readBits(b, 1) == 0 && zeros < 31)
        zeros++;
    return ((1u << zeros) - 1) + readBits(b, zeros);
}

// chroma_format_idc and the luma and chroma bit depths of an HEVC SPS (ITU-T H.265 7.3.2.2), which
// hvcC repeats. 0 when the SPS ends before them
static int hevcSpsFormat(const uint8_t *sps, size_t size, unsigned *chroma, unsigned *lumaDepth, unsigned *chromaDepth)
{
    uint8_t rbsp[512];
    BitReader b = { rbsp, 0, 0 };

    if (size < 2)
        return 0;
    b.bits = unescapeNal(sps + 2, size - 2, rbsp, sizeof(rbsp)) * 8;
    readBits(&b, 4);                                    // sps_video_parameter_set_id
    unsigned subLayers = readBits(&b, 3);               // sps_max_sub_layers_minus1
    readBits(&b, 1);                                    // sps_temporal_id_nesting_flag
    b.at += 96;                                         // the general profile, tier and level
    unsigned profilePresent = 0, levelPresent = 0;
    for (unsigned i = 0; i < subLayers; i++) {
        profilePresent |= readBits(&b, 1) << i;
        levelPresent |= readBits(&b, 1) << i;
    }
    if (subLayers > 0)
        b.at += 2 * (8 - subLayers);                    // reserved_zero_2bits
    for (unsigned i = 0; i < subLayers; i++)
        b.at += ((profilePresent >> i) & 1) * 88 + ((levelPresent >> i) & 1) * 8;
    readUe(&b);                                         // sps_seq_parameter_set_id
    *chroma = readUe(&b);
    if (*chroma == 3)
        readBits(&b, 1);                                // separate_colour_plane_flag
    readUe(&b);                                         // pic_width_in_luma_samples
    readUe(&b);                                         // pic_height_in_luma_samples
    if (readBits(&b, 1))                                // conformance_window_flag
        for (int i = 0; i < 4; i++)
            readUe(&b);
    *lumaDepth = readUe(&b) + 8;
    *chromaDepth = readUe(&b) + 8;
    return b.at <= b.bits && *chroma <= 3 && *lumaDepth <= 15 && *chromaDepth <= 15;      // hvcC keeps depth - 8 in 3 bits
}

OSStatus CMVideoFormatDescriptionCreateFromHEVCParameterSets(CFAllocatorRef allocator, size_t count, const uint8_t *const *sets,
                                                             const size_t *sizes, int nalUnitHeaderLength, CFDictionaryRef extensions,
                                                             CMFormatDescriptionRef *formatDescriptionOut)
{
    if (count < 3 || sets == NULL || sizes == NULL || formatDescriptionOut == NULL ||
        (nalUnitHeaderLength != 1 && nalUnitHeaderLength != 2 && nalUnitHeaderLength != 4))
        return kCMFormatDescriptionError_InvalidParameter;
    // a VPS (32), an SPS (33) and a PPS (34) are required. SEI prefix and suffix (39, 40) may come along
    const uint8_t *sps = NULL;
    size_t spsSize = 0;
    int have[3] = { 0, 0, 0 };
    for (size_t i = 0; i < count; i++) {
        if (sets[i] == NULL || sizes[i] < 3 || sizes[i] > 0xffff)
            return kCMFormatDescriptionError_InvalidParameter;
        int type = (sets[i][0] >> 1) & 0x3f;
        if (type >= 32 && type <= 34)
            have[type - 32] = 1;
        if (type == 33 && sps == NULL) {
            sps = sets[i];
            spsSize = sizes[i];
        }
    }
    if (!have[0] || !have[1] || !have[2])
        return kCMFormatDescriptionError_InvalidParameter;

    // general_profile_space .. general_level_idc: the 12 bytes of profile_tier_level after the SPS's
    // two-byte header and its first byte (vps id, max sub layers, temporal id nesting)
    uint8_t ptl[13];
    memset(ptl, 0, sizeof(ptl));
    unsigned chroma, lumaDepth, chromaDepth;
    if (unescapeNal(sps + 2, spsSize - 2, ptl, sizeof(ptl)) < sizeof(ptl) ||
        !hevcSpsFormat(sps, spsSize, &chroma, &lumaDepth, &chromaDepth))
        return kCMFormatDescriptionError_InvalidParameter;
    uint8_t head[23] = {
        1,                              // configurationVersion
        ptl[1],                         // profile space, tier, profile idc
        ptl[2], ptl[3], ptl[4], ptl[5], // profile compatibility flags
        ptl[6], ptl[7], ptl[8], ptl[9], ptl[10], ptl[11],      // constraint indicator flags
        ptl[12],                        // level idc
        0xf0, 0x00,                     // min_spatial_segmentation_idc 0
        0xfc,                           // parallelismType 0
        (uint8_t)(0xfc | chroma),       // chroma_format_idc, from the SPS
        (uint8_t)(0xf8 | (lumaDepth - 8)), (uint8_t)(0xf8 | (chromaDepth - 8)),       // bit depths, from the SPS
        0x00, 0x00,                     // avgFrameRate unknown
        (uint8_t)(0x0c | (nalUnitHeaderLength - 1)),   // one temporal layer, nested, length size
        0,                              // numOfArrays, below
    };
    CFMutableDataRef hvcC = CFDataCreateMutable(allocator, 0);
    if (hvcC == NULL)
        return kCMFormatDescriptionError_AllocationFailed;
    uint8_t arrays = 0;
    for (int type = 32; type <= 40; type++)
        for (size_t i = 0; i < count; i++)
            if (((sets[i][0] >> 1) & 0x3f) == type) {
                arrays++;
                break;
            }
    head[22] = arrays;
    CFDataAppendBytes(hvcC, head, sizeof(head));
    for (int type = 32; type <= 40; type++) {
        uint16_t n = 0;
        for (size_t i = 0; i < count; i++)
            n += ((sets[i][0] >> 1) & 0x3f) == type;
        if (n == 0)
            continue;
        uint8_t arr[3] = { (uint8_t)(0x80 | type), (uint8_t)(n >> 8), (uint8_t)n };      // array_completeness set
        CFDataAppendBytes(hvcC, arr, 3);
        for (size_t i = 0; i < count; i++)
            if (((sets[i][0] >> 1) & 0x3f) == type) {
                uint8_t len[2] = { (uint8_t)(sizes[i] >> 8), (uint8_t)sizes[i] };
                CFDataAppendBytes(hvcC, len, 2);
                CFDataAppendBytes(hvcC, sets[i], (CFIndex)sizes[i]);
            }
    }

    // the caller's extensions, with the atoms dictionary holding hvcC
    CFMutableDictionaryRef ext = extensions != NULL
        ? CFDictionaryCreateMutableCopy(allocator, 0, extensions)
        : CFDictionaryCreateMutable(allocator, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionaryRef given = ext ? CFDictionaryGetValue(ext, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms) : NULL;
    CFMutableDictionaryRef atoms = given != NULL && CFGetTypeID(given) == CFDictionaryGetTypeID()
        ? CFDictionaryCreateMutableCopy(allocator, 0, given)
        : CFDictionaryCreateMutable(allocator, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (ext == NULL || atoms == NULL) {
        if (ext)
            CFRelease(ext);
        if (atoms)
            CFRelease(atoms);
        CFRelease(hvcC);
        return kCMFormatDescriptionError_AllocationFailed;
    }
    CFDictionarySetValue(atoms, CFSTR("hvcC"), hvcC);
    CFDictionarySetValue(ext, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms);
    OSStatus err = CMVideoFormatDescriptionCreate(allocator, kCMVideoCodecType_HEVC, 0, 0, ext, formatDescriptionOut);
    CFRelease(ext);
    CFRelease(atoms);
    CFRelease(hvcC);
    return err;
}

// the parameter sets of an hvcC atom, in their order there, for 'hvc1' and 'hev1' descriptions
OSStatus CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(CMFormatDescriptionRef desc, size_t index, const uint8_t **pointerOut,
                                                            size_t *sizeOut, size_t *countOut, int *headerLengthOut)
{
    if (!isA(desc, FormatID()))
        return kCMFormatDescriptionError_InvalidParameter;
    CFDictionaryRef atoms = CMFormatDescriptionGetExtension(desc, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    CFDataRef hvcC = atoms && CFGetTypeID(atoms) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(atoms, CFSTR("hvcC")) : NULL;
    if ((desc->subType != kCMVideoCodecType_HEVC && desc->subType != 'hev1') || hvcC == NULL ||
        CFGetTypeID(hvcC) != CFDataGetTypeID())
        return kCMFormatDescriptionError_ValueNotAvailable;

    const uint8_t *p = CFDataGetBytePtr(hvcC), *end = p + CFDataGetLength(hvcC);
    if (end - p < 23)
        return kCMFormatDescriptionError_ValueNotAvailable;
    int lengthSize = (p[21] & 3) + 1;
    unsigned arrays = p[22];
    const uint8_t *found = NULL;
    size_t foundSize = 0, count = 0;

    p += 23;
    for (unsigned a = 0; a < arrays; a++) {
        if (end - p < 3)
            return kCMFormatDescriptionError_ValueNotAvailable;
        unsigned n = (unsigned)p[1] << 8 | p[2];
        p += 3;
        for (unsigned i = 0; i < n; i++) {
            if (end - p < 2)
                return kCMFormatDescriptionError_ValueNotAvailable;
            size_t size = (size_t)p[0] << 8 | p[1];
            p += 2;
            if ((size_t)(end - p) < size)
                return kCMFormatDescriptionError_ValueNotAvailable;
            if (count == index) {
                found = p;
                foundSize = size;
            }
            count++;
            p += size;
        }
    }
    if (countOut)
        *countOut = count;
    if (headerLengthOut)
        *headerLengthOut = lengthSize;
    if (pointerOut == NULL && sizeOut == NULL)
        return noErr;
    if (found == NULL)
        return kCMFormatDescriptionError_InvalidParameter;
    if (pointerOut)
        *pointerOut = found;
    if (sizeOut)
        *sizeOut = foundSize;
    return noErr;
}

Boolean CMFormatDescriptionEqual(CMFormatDescriptionRef a, CMFormatDescriptionRef b)
{
    if (a == b)
        return true;
    if (!isA(a, FormatID()) || !isA(b, FormatID()))
        return false;
    if (a->mediaType != b->mediaType || a->subType != b->subType || a->dimensions.width != b->dimensions.width ||
        a->dimensions.height != b->dimensions.height)
        return false;
    if (a->extensions == NULL || b->extensions == NULL)
        return a->extensions == b->extensions;
    return CFEqual(a->extensions, b->extensions);
}

// no audio format descriptions are made here, so no sample buffer carries PCM to copy out
OSStatus CMSampleBufferCopyPCMDataIntoAudioBufferList(CMSampleBufferRef s, int32_t frameOffset, int32_t numFrames, void *bufferList)
{
    if (s == NULL || bufferList == NULL)
        return kCMSampleBufferError_RequiredParameterMissing;
    return kCMSampleBufferError_InvalidSampleData;
}

// a memory pool hands out the default allocator, blocks are not recycled
struct opaqueCMMemoryPool {
    CFRuntimeBase base;
    Boolean invalid;
};

DEFINE_CLASS(MemoryPool, "CMMemoryPool", NULL)

CFTypeRef CMMemoryPoolCreate(CFDictionaryRef options)
{
    return createInstance(NULL, MemoryPoolID(), sizeof(struct opaqueCMMemoryPool));
}

CFAllocatorRef CMMemoryPoolGetAllocator(CFTypeRef pool)
{
    return kCFAllocatorDefault;
}

void CMMemoryPoolInvalidate(CFTypeRef pool)
{
    if (isA(pool, MemoryPoolID()))
        ((struct opaqueCMMemoryPool *)pool)->invalid = true;
}

void CMMemoryPoolFlush(CFTypeRef pool)
{
}

CFTypeID CMMemoryPoolGetTypeID(void)
{
    return MemoryPoolID();
}

CMTime CMSyncConvertTime(CMTime time, CMClockRef fromClockOrTimebase, CMClockRef toClockOrTimebase)
{
    (void)fromClockOrTimebase;
    (void)toClockOrTimebase;
    return time;
}
