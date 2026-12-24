// VideoToolbox.h - hardware-accelerated video decompression and compression API
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef VIDEOTOOLBOX_H
#define VIDEOTOOLBOX_H

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kVTPropertyNotSupportedErr = -12900,
    kVTPropertyReadOnlyErr = -12901,
    kVTParameterErr = -12902,
    kVTInvalidSessionErr = -12903,
    kVTAllocationFailedErr = -12904,
    kVTPixelTransferNotSupportedErr = -12905,
    kVTCouldNotFindVideoDecoderErr = -12906,
    kVTCouldNotCreateInstanceErr = -12907,
    kVTCouldNotFindVideoEncoderErr = -12908,
    kVTVideoDecoderBadDataErr = -12909,
    kVTVideoDecoderUnsupportedDataFormatErr = -12910,
    kVTVideoDecoderMalfunctionErr = -12911,
    kVTVideoEncoderMalfunctionErr = -12912,
    kVTVideoDecoderNotAvailableNowErr = -12913,
    kVTImageRotationNotSupportedErr = -12914,
    kVTVideoEncoderNotAvailableNowErr = -12915,
    kVTFormatDescriptionChangeNotSupportedErr = -12916,
    kVTInsufficientSourceColorDataErr = -12917,
    kVTCouldNotCreateColorCorrectionDataErr = -12918,
    kVTColorSyncTransformConvertFailedErr = -12919,
    kVTVideoDecoderAuthorizationErr = -12210,
    kVTVideoEncoderAuthorizationErr = -12211,
    kVTColorCorrectionPixelTransferFailedErr = -12212,
    kVTMultiPassStorageIdentifierMismatchErr = -12213,
    kVTMultiPassStorageInvalidErr = -12214,
    kVTFrameSiloInvalidTimeStampErr = -12215,
    kVTFrameSiloInvalidTimeRangeErr = -12216,
    kVTCouldNotFindTemporalFilterErr = -12217,
    kVTPixelTransferNotPermittedErr = -12218,
    kVTColorCorrectionImageRotationFailedErr = -12219,
    kVTVideoDecoderRemovedErr = -17690,
    kVTSessionMalfunctionErr = -17691,
    kVTVideoDecoderNeedsRosettaErr = -17692,
    kVTVideoEncoderNeedsRosettaErr = -17693,
    kVTVideoDecoderReferenceMissingErr = -17694,
    kVTVideoDecoderCallbackMessagingErr = -17695,
    kVTVideoDecoderUnknownErr = -17696
};

typedef uint32_t VTDecodeFrameFlags;
typedef uint32_t VTDecodeInfoFlags;
typedef uint32_t VTEncodeInfoFlags;

enum {
    kVTDecodeFrame_EnableAsynchronousDecompression = 1u << 0,
    kVTDecodeFrame_DoNotOutputFrame = 1u << 1,
    kVTDecodeFrame_1xRealTimePlayback = 1u << 2,
    kVTDecodeFrame_EnableTemporalProcessing = 1u << 3
};

enum {
    kVTDecodeInfo_Asynchronous = 1u << 0,
    kVTDecodeInfo_FrameDropped = 1u << 1,
    kVTDecodeInfo_ImageBufferModifiable = 1u << 2
};

typedef CFTypeRef VTSessionRef;
typedef struct OpaqueVTDecompressionSession *VTDecompressionSessionRef;
typedef struct OpaqueVTCompressionSession *VTCompressionSessionRef;
typedef struct OpaqueVTPixelTransferSession *VTPixelTransferSessionRef;

typedef void (*VTDecompressionOutputCallback)(void *decompressionOutputRefCon,
                                              void *sourceFrameRefCon,
                                              OSStatus status,
                                              VTDecodeInfoFlags infoFlags,
                                              CVImageBufferRef imageBuffer,
                                              CMTime presentationTimeStamp,
                                              CMTime presentationDuration);

typedef struct VTDecompressionOutputCallbackRecord {
    VTDecompressionOutputCallback decompressionOutputCallback;
    void *decompressionOutputRefCon;
} VTDecompressionOutputCallbackRecord;

typedef void (*VTCompressionOutputCallback)(void *outputCallbackRefCon,
                                            void *sourceFrameRefCon,
                                            OSStatus status,
                                            VTEncodeInfoFlags infoFlags,
                                            CMSampleBufferRef sampleBuffer);

#ifdef __BLOCKS__
typedef void (^VTDecompressionOutputHandler)(OSStatus status,
                                             VTDecodeInfoFlags infoFlags,
                                             CVImageBufferRef imageBuffer,
                                             CMTime presentationTimeStamp,
                                             CMTime presentationDuration);
#endif

extern const CFStringRef kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder;
extern const CFStringRef kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder;
extern const CFStringRef kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder;
extern const CFStringRef kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder;
extern const CFStringRef kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder;
extern const CFStringRef kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder;

CFTypeID VTDecompressionSessionGetTypeID(void);
Boolean VTIsHardwareDecodeSupported(CMVideoCodecType codecType);
void VTRegisterProfessionalVideoWorkflowVideoDecoders(void);
void VTRegisterSupplementalVideoDecoderIfAvailable(CMVideoCodecType codecType);

OSStatus VTDecompressionSessionCreate(CFAllocatorRef allocator,
                                      CMVideoFormatDescriptionRef videoFormatDescription,
                                      CFDictionaryRef videoDecoderSpecification,
                                      CFDictionaryRef destinationImageBufferAttributes,
                                      const VTDecompressionOutputCallbackRecord *outputCallback,
                                      VTDecompressionSessionRef *decompressionSessionOut);

void VTDecompressionSessionInvalidate(VTDecompressionSessionRef session);

OSStatus VTDecompressionSessionDecodeFrame(VTDecompressionSessionRef session,
                                           CMSampleBufferRef sampleBuffer,
                                           VTDecodeFrameFlags decodeFlags,
                                           void *sourceFrameRefCon,
                                           VTDecodeInfoFlags *infoFlagsOut);

#ifdef __BLOCKS__
OSStatus VTDecompressionSessionDecodeFrameWithOutputHandler(VTDecompressionSessionRef session,
                                                            CMSampleBufferRef sampleBuffer,
                                                            VTDecodeFrameFlags decodeFlags,
                                                            VTDecodeInfoFlags *infoFlagsOut,
                                                            VTDecompressionOutputHandler outputHandler);
#endif

OSStatus VTDecompressionSessionWaitForAsynchronousFrames(VTDecompressionSessionRef session);
OSStatus VTDecompressionSessionFinishDelayedFrames(VTDecompressionSessionRef session);
Boolean VTDecompressionSessionCanAcceptFormatDescription(VTDecompressionSessionRef session,
                                                         CMFormatDescriptionRef newFormatDesc);

OSStatus VTSessionSetProperty(VTSessionRef session, CFStringRef propertyKey, CFTypeRef propertyValue);
OSStatus VTSessionCopyProperty(VTSessionRef session, CFStringRef propertyKey, CFAllocatorRef allocator, void *propertyValueOut);
OSStatus VTSessionSetProperties(VTSessionRef session, CFDictionaryRef propertyDictionary);

OSStatus VTCreateCGImageFromCVPixelBuffer(CVPixelBufferRef pixelBuffer, CFDictionaryRef options, CGImageRef *imageOut);

OSStatus VTCopyVideoEncoderList(CFDictionaryRef options, CFArrayRef *listOfVideoEncodersOut);
void VTRegisterProfessionalVideoWorkflowVideoEncoders(void);
OSStatus VTCopySupportedPropertyDictionaryForEncoder(int32_t width, int32_t height, CMVideoCodecType codecType,
                                                     CFDictionaryRef encoderSpecification, CFStringRef *encoderIDOut,
                                                     CFDictionaryRef *supportedPropertiesOut);
OSStatus VTCompressionSessionPrepareToEncodeFrames(VTCompressionSessionRef session);
OSStatus VTCompressionSessionCreate(CFAllocatorRef allocator, int32_t width, int32_t height,
                                    CMVideoCodecType codecType, CFDictionaryRef encoderSpecification,
                                    CFDictionaryRef sourceImageBufferAttributes, CFAllocatorRef compressedDataAllocator,
                                    VTCompressionOutputCallback outputCallback, void *outputCallbackRefCon,
                                    VTCompressionSessionRef *compressionSessionOut);

#ifdef __cplusplus
}
#endif

#endif
