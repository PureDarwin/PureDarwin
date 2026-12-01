// VideoToolbox.c - sessions over the codecs this system has, which is none
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// callers learn there is no decoder or encoder for their format and use their own software codecs

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <CoreGraphics/CGImage.h>
#include <CoreGraphics/CGDataProvider.h>
#include <limits.h>

typedef CFTypeRef VTSessionRef;
typedef struct OpaqueVTDecompressionSession *VTDecompressionSessionRef;
typedef struct OpaqueVTCompressionSession *VTCompressionSessionRef;
typedef uint32_t VTDecodeFrameFlags, VTDecodeInfoFlags, VTEncodeInfoFlags;

enum {
    kVTPropertyNotSupportedErr = -12900,
    kVTParameterErr = -12902,
    kVTInvalidSessionErr = -12903,
    kVTCouldNotFindVideoDecoderErr = -12906,
    kVTCouldNotFindVideoEncoderErr = -12908,
};

#define KEY(name) const CFStringRef name = CFSTR(#name);
KEY(kVTCompressionPropertyKey_AllowFrameReordering)
KEY(kVTCompressionPropertyKey_AverageBitRate)
KEY(kVTCompressionPropertyKey_BaseLayerFrameRateFraction)
KEY(kVTCompressionPropertyKey_ConstantBitRate)
KEY(kVTCompressionPropertyKey_ColorPrimaries)
KEY(kVTCompressionPropertyKey_ExpectedFrameRate)
KEY(kVTCompressionPropertyKey_MaxFrameDelayCount)
KEY(kVTCompressionPropertyKey_MaxKeyFrameInterval)
KEY(kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality)
KEY(kVTCompressionPropertyKey_ProfileLevel)
KEY(kVTCompressionPropertyKey_RealTime)
KEY(kVTCompressionPropertyKey_TransferFunction)
KEY(kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder)
KEY(kVTCompressionPropertyKey_YCbCrMatrix)
KEY(kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder)
KEY(kVTEncodeFrameOptionKey_ForceKeyFrame)
KEY(kVTProfileLevel_H264_Baseline_AutoLevel)
KEY(kVTProfileLevel_H264_Main_AutoLevel)
KEY(kVTProfileLevel_H264_High_AutoLevel)
KEY(kVTCompressionPropertyKey_DataRateLimits)
KEY(kVTProfileLevel_H264_Baseline_3_0)
KEY(kVTProfileLevel_H264_Baseline_3_1)
KEY(kVTProfileLevel_H264_Baseline_3_2)
KEY(kVTProfileLevel_H264_Baseline_4_0)
KEY(kVTProfileLevel_H264_Baseline_4_1)
KEY(kVTProfileLevel_H264_Baseline_4_2)
KEY(kVTProfileLevel_H264_Baseline_5_0)
KEY(kVTProfileLevel_H264_Baseline_5_1)
KEY(kVTProfileLevel_H264_Baseline_5_2)
KEY(kVTProfileLevel_H264_Main_3_0)
KEY(kVTProfileLevel_H264_Main_3_1)
KEY(kVTProfileLevel_H264_Main_3_2)
KEY(kVTProfileLevel_H264_Main_4_0)
KEY(kVTProfileLevel_H264_Main_4_1)
KEY(kVTProfileLevel_H264_Main_4_2)
KEY(kVTProfileLevel_H264_Main_5_0)
KEY(kVTProfileLevel_H264_Main_5_1)
KEY(kVTProfileLevel_H264_Main_5_2)
KEY(kVTProfileLevel_H264_High_3_0)
KEY(kVTProfileLevel_H264_High_3_1)
KEY(kVTProfileLevel_H264_High_3_2)
KEY(kVTProfileLevel_H264_High_4_0)
KEY(kVTProfileLevel_H264_High_4_1)
KEY(kVTProfileLevel_H264_High_4_2)
KEY(kVTProfileLevel_H264_High_5_0)
KEY(kVTProfileLevel_H264_High_5_1)
KEY(kVTProfileLevel_H264_High_5_2)
KEY(kVTVideoEncoderList_EncoderName)
KEY(kVTVideoEncoderList_EncoderID)
KEY(kVTVideoEncoderList_CodecType)
KEY(kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder)
KEY(kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder)
KEY(kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder)
KEY(kVTVideoEncoderSpecification_EnableLowLatencyRateControl)
KEY(kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder)

Boolean VTIsHardwareDecodeSupported(CMVideoCodecType codecType)
{
    (void)codecType;
    return false;
}

// there are no supplemental decoders to register, VP9 and AV1 included
void VTRegisterProfessionalVideoWorkflowVideoDecoders(void)
{
    // This system has no professional codec providers to register.
}

void VTRegisterSupplementalVideoDecoderIfAvailable(CMVideoCodecType codecType)
{
    (void)codecType;
}

OSStatus VTDecompressionSessionCreate(CFAllocatorRef allocator, CMVideoFormatDescriptionRef videoFormatDescription,
                                      CFDictionaryRef videoDecoderSpecification, CFDictionaryRef destinationImageBufferAttributes,
                                      const void *outputCallback, VTDecompressionSessionRef *decompressionSessionOut)
{
    (void)allocator;
    (void)videoDecoderSpecification;
    (void)destinationImageBufferAttributes;
    (void)outputCallback;
    if (decompressionSessionOut == NULL || videoFormatDescription == NULL)
        return kVTParameterErr;
    *decompressionSessionOut = NULL;
    return kVTCouldNotFindVideoDecoderErr;
}

// no session is ever created, so every session handed in is not one of ours
OSStatus VTDecompressionSessionDecodeFrame(VTDecompressionSessionRef session, CMSampleBufferRef sampleBuffer,
                                           VTDecodeFrameFlags decodeFlags, void *sourceFrameRefCon, VTDecodeInfoFlags *infoFlagsOut)
{
    (void)session;
    (void)sampleBuffer;
    (void)decodeFlags;
    (void)sourceFrameRefCon;
    if (infoFlagsOut)
        *infoFlagsOut = 0;
    return kVTInvalidSessionErr;
}

OSStatus VTDecompressionSessionWaitForAsynchronousFrames(VTDecompressionSessionRef session)
{
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

void VTDecompressionSessionInvalidate(VTDecompressionSessionRef session)
{
    (void)session;
}

OSStatus VTCompressionSessionCreate(CFAllocatorRef allocator, int32_t width, int32_t height, CMVideoCodecType codecType,
                                    CFDictionaryRef encoderSpecification, CFDictionaryRef sourceImageBufferAttributes,
                                    CFAllocatorRef compressedDataAllocator, const void *outputCallback, void *outputCallbackRefCon,
                                    VTCompressionSessionRef *compressionSessionOut)
{
    (void)allocator;
    (void)codecType;
    (void)encoderSpecification;
    (void)sourceImageBufferAttributes;
    (void)compressedDataAllocator;
    (void)outputCallback;
    (void)outputCallbackRefCon;
    if (compressionSessionOut == NULL || width <= 0 || height <= 0)
        return kVTParameterErr;
    *compressionSessionOut = NULL;
    return kVTCouldNotFindVideoEncoderErr;
}

OSStatus VTCompressionSessionEncodeFrame(VTCompressionSessionRef session, CVImageBufferRef imageBuffer, CMTime presentationTimeStamp,
                                         CMTime duration, CFDictionaryRef frameProperties, void *sourceFrameRefcon,
                                         VTEncodeInfoFlags *infoFlagsOut)
{
    (void)session;
    (void)imageBuffer;
    (void)presentationTimeStamp;
    (void)duration;
    (void)frameProperties;
    (void)sourceFrameRefcon;
    if (infoFlagsOut)
        *infoFlagsOut = 0;
    return kVTInvalidSessionErr;
}

typedef void (^VTCompressionOutputHandler)(OSStatus status, VTEncodeInfoFlags infoFlags, CMSampleBufferRef sampleBuffer);

OSStatus VTCompressionSessionEncodeFrameWithOutputHandler(VTCompressionSessionRef session, CVImageBufferRef imageBuffer,
                                                          CMTime presentationTimeStamp, CMTime duration,
                                                          CFDictionaryRef frameProperties, VTEncodeInfoFlags *infoFlagsOut,
                                                          VTCompressionOutputHandler outputHandler)
{
    (void)outputHandler;
    return VTCompressionSessionEncodeFrame(session, imageBuffer, presentationTimeStamp, duration, frameProperties,
                                           NULL, infoFlagsOut);
}

OSStatus VTCompressionSessionCompleteFrames(VTCompressionSessionRef session, CMTime completeUntilPresentationTimeStamp)
{
    (void)completeUntilPresentationTimeStamp;
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

void VTCompressionSessionInvalidate(VTCompressionSessionRef session)
{
    (void)session;
}

OSStatus VTSessionSetProperty(VTSessionRef session, CFStringRef propertyKey, CFTypeRef propertyValue)
{
    (void)propertyKey;
    (void)propertyValue;
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

OSStatus VTSessionCopyProperty(VTSessionRef session, CFStringRef propertyKey, CFAllocatorRef allocator, void *propertyValueOut)
{
    (void)propertyKey;
    (void)allocator;
    if (propertyValueOut)
        *(CFTypeRef *)propertyValueOut = NULL;
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

OSStatus VTSessionCopySupportedPropertyDictionary(VTSessionRef session, CFDictionaryRef *supportedPropertyDictionaryOut)
{
    if (supportedPropertyDictionaryOut)
        *supportedPropertyDictionaryOut = NULL;
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

KEY(kVTCompressionPropertyKey_CalculateMeanSquaredError)
KEY(kVTCompressionPropertyKey_ContentLightLevelInfo)
KEY(kVTCompressionPropertyKey_EncoderID)
KEY(kVTCompressionPropertyKey_HDRMetadataInsertionMode)
KEY(kVTCompressionPropertyKey_MasteringDisplayColorVolume)
KEY(kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration)
KEY(kVTCompressionPropertyKey_OutputBitDepth)
KEY(kVTCompressionPropertyKey_PixelTransferProperties)
KEY(kVTCompressionPropertyKey_ReferenceBufferCount)
KEY(kVTEncodeFrameOptionKey_BaseFrameQP)
KEY(kVTHDRMetadataInsertionMode_Auto)
KEY(kVTPixelTransferPropertyKey_ScalingMode)
KEY(kVTProfileLevel_HEVC_Main_AutoLevel)
KEY(kVTProfileLevel_HEVC_Main10_AutoLevel)
KEY(kVTProfileLevel_HEVC_Main42210_AutoLevel)
KEY(kVTSampleAttachmentKey_QualityMetrics)
KEY(kVTSampleAttachmentQualityMetricsKey_LumaMeanSquaredError)
KEY(kVTSampleAttachmentQualityMetricsKey_ChromaBlueMeanSquaredError)
KEY(kVTSampleAttachmentQualityMetricsKey_ChromaRedMeanSquaredError)
KEY(kVTScalingMode_CropSourceToCleanAperture)

Boolean VTDecompressionSessionCanAcceptFormatDescription(VTDecompressionSessionRef session, CMFormatDescriptionRef newFormatDesc)
{
    return false;
}

// no pixel transfer either: callers convert and scale images themselves
typedef struct OpaqueVTPixelTransferSession *VTPixelTransferSessionRef;

OSStatus VTPixelTransferSessionCreate(CFAllocatorRef allocator, VTPixelTransferSessionRef *sessionOut)
{
    if (sessionOut == NULL)
        return kVTParameterErr;
    *sessionOut = NULL;
    return kVTPropertyNotSupportedErr;
}

OSStatus VTPixelTransferSessionTransferImage(VTPixelTransferSessionRef session, CVPixelBufferRef source, CVPixelBufferRef destination)
{
    return kVTInvalidSessionErr;
}

void VTPixelTransferSessionInvalidate(VTPixelTransferSessionRef session)
{
}

// no encoder is installed, so the list is empty
OSStatus VTCopyVideoEncoderList(CFDictionaryRef options, CFArrayRef *listOfVideoEncodersOut)
{
    if (listOfVideoEncodersOut == NULL)
        return kVTParameterErr;
    *listOfVideoEncodersOut = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return 0;
}

// no compression session is ever made, so none has a pool
CFTypeRef VTCompressionSessionGetPixelBufferPool(VTCompressionSessionRef session)
{
    return NULL;
}

OSStatus VTDecompressionSessionDecodeFrameWithOutputHandler(VTDecompressionSessionRef session, CMSampleBufferRef sampleBuffer,
                                                            VTDecodeFrameFlags decodeFlags, VTDecodeInfoFlags *infoFlagsOut,
                                                            void *outputHandler)
{
    if (infoFlagsOut)
        *infoFlagsOut = 0;
    return kVTInvalidSessionErr;
}

OSStatus VTCreateCGImageFromCVPixelBuffer(CVPixelBufferRef buffer, CFDictionaryRef options, CGImageRef *imageOut)
{
    if (!imageOut)
        return kVTParameterErr;
    *imageOut = NULL;
    if (!buffer || options || CFGetTypeID(buffer) != CVPixelBufferGetTypeID())
        return kVTParameterErr;

    OSType format = CVPixelBufferGetPixelFormatType(buffer);
    CGBitmapInfo bitmap;
    if (format == kCVPixelFormatType_32BGRA)
        bitmap = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
    else if (format == kCVPixelFormatType_32ARGB)
        bitmap = kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedFirst;
    else
        return -12905; // kVTPixelTransferNotSupportedErr

    size_t width = CVPixelBufferGetWidth(buffer), height = CVPixelBufferGetHeight(buffer);
    size_t stride = CVPixelBufferGetBytesPerRow(buffer);
    if (!width || !height || width > stride / 4 || height > (size_t)LONG_MAX / stride)
        return kVTParameterErr;

    CVReturn result = CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    if (result != kCVReturnSuccess)
        return result;
    const UInt8 *base = CVPixelBufferGetBaseAddress(buffer);
    CFDataRef data = base ? CFDataCreate(NULL, base, (CFIndex)(stride * height)) : NULL;
    CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    if (!data)
        return -12904; // kVTAllocationFailedErr

    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    if (provider && space)
        *imageOut = CGImageCreate(width, height, 8, 32, stride, space, bitmap, provider, NULL, false, kCGRenderingIntentDefault);
    if (provider)
        CGDataProviderRelease(provider);
    if (space)
        CGColorSpaceRelease(space);
    return *imageOut ? noErr : -12904;
}
