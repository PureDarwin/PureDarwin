// CoreImage.m - CoreImage.framework: the image classes are QuartzCore's, feature detectors find nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#include <CoreGraphics/CoreGraphics.h>

NSString *const CIDetectorAccuracy = @"CIDetectorAccuracy";
NSString *const CIDetectorAccuracyLow = @"CIDetectorAccuracyLow";
NSString *const CIDetectorAccuracyHigh = @"CIDetectorAccuracyHigh";
NSString *const CIDetectorTypeFace = @"CIDetectorTypeFace";
NSString *const CIDetectorTypeText = @"CIDetectorTypeText";
NSString *const CIDetectorTypeQRCode = @"CIDetectorTypeQRCode";
NSString *const CIDetectorTypeRectangle = @"CIDetectorTypeRectangle";

@interface CIDetector : NSObject
@end

@implementation CIDetector
+ (instancetype)detectorOfType:(NSString *)type context:(id)context options:(NSDictionary *)options { return nil; }
- (NSArray *)featuresInImage:(id)image { return @[]; }
- (NSArray *)featuresInImage:(id)image options:(NSDictionary *)options { return @[]; }
@end

// filter attribute, context, sampler and option names
NSString *const kCIAttributeClass = @"CIAttributeClass";
NSString *const kCIAttributeDefault = @"CIAttributeDefault";
NSString *const kCIAttributeDisplayName = @"CIAttributeDisplayName";
NSString *const kCIAttributeFilterCategories = @"CIAttributeFilterCategories";
NSString *const kCIAttributeFilterDisplayName = @"CIAttributeFilterDisplayName";
NSString *const kCIAttributeIdentity = @"CIAttributeIdentity";
NSString *const kCIAttributeMax = @"CIAttributeMax";
NSString *const kCIAttributeMin = @"CIAttributeMin";
NSString *const kCIAttributeSliderMax = @"CIAttributeSliderMax";
NSString *const kCIAttributeSliderMin = @"CIAttributeSliderMin";
NSString *const kCIAttributeType = @"CIAttributeType";
NSString *const kCIAttributeTypeAngle = @"CIAttributeTypeAngle";
NSString *const kCIAttributeTypeBoolean = @"CIAttributeTypeBoolean";
NSString *const kCIAttributeTypeCount = @"CIAttributeTypeCount";
NSString *const kCIAttributeTypeDistance = @"CIAttributeTypeDistance";
NSString *const kCIAttributeTypeGradient = @"CIAttributeTypeGradient";
NSString *const kCIAttributeTypeImage = @"CIAttributeTypeImage";
NSString *const kCIAttributeTypeInteger = @"CIAttributeTypeInteger";
NSString *const kCIAttributeTypeScalar = @"CIAttributeTypeScalar";
NSString *const kCIAttributeTypeTime = @"CIAttributeTypeTime";
NSString *const kCICategoryStillImage = @"CICategoryStillImage";
NSString *const kCIInputImageKey = @"inputImage";
NSString *const kCIContextWorkingColorSpace = @"working_color_space";
NSString *const kCIContextAllowLowPower = @"allow_low_power";
NSString *const kCIImageColorSpace = @"CIImageColorSpace";
NSString *const kCIApplyOptionDefinition = @"definition";
NSString *const kCISamplerFilterMode = @"CISamplerFilterMode";
NSString *const kCISamplerFilterLinear = @"CISamplerFilterLinear";
NSString *const kCISamplerFilterNearest = @"CISamplerFilterNearest";
NSString *const kCISamplerWrapMode = @"CISamplerWrapMode";
NSString *const kCISamplerWrapBlack = @"CISamplerWrapBlack";
NSString *const kCISamplerWrapClamp = @"CISamplerWrapClamp";
const int kCIFormatARGB8 = 264;

static NSError *noKernels(void)
{
    return [NSError errorWithDomain:@"CIKernel" code:1 userInfo:@{ NSLocalizedDescriptionKey : @"Core Image kernels are not available" }];
}

// there is no kernel compiler, so a kernel can not be made from source or a Metal library
@interface CIKernel : NSObject
@end
@implementation CIKernel
+ (instancetype)kernelWithString:(NSString *)string { return nil; }
+ (NSArray *)kernelsWithString:(NSString *)string { return @[]; }
+ (instancetype)kernelWithFunctionName:(NSString *)name fromMetalLibraryData:(NSData *)data error:(NSError **)error
{
    if (error)
        *error = noKernels();
    return nil;
}
+ (instancetype)kernelWithFunctionName:(NSString *)name fromMetalLibraryData:(NSData *)data outputPixelFormat:(int)format
                                 error:(NSError **)error
{
    return [self kernelWithFunctionName:name fromMetalLibraryData:data error:error];
}
- (id)applyWithExtent:(CGRect)extent roiCallback:(id)callback arguments:(NSArray *)args { return nil; }
@end

@interface CIColorKernel : CIKernel
@end
@implementation CIColorKernel
- (id)applyWithExtent:(CGRect)extent arguments:(NSArray *)args { return nil; }
@end

@interface CIBlendKernel : CIColorKernel
@end
@implementation CIBlendKernel
- (id)applyWithForeground:(id)foreground background:(id)background { return nil; }
@end

@interface CISampler : NSObject
@end
@implementation CISampler {
    id _image;
}
+ (instancetype)samplerWithImage:(id)image { return [[[self alloc] initWithImage:image] autorelease]; }
+ (instancetype)samplerWithImage:(id)image options:(NSDictionary *)options { return [self samplerWithImage:image]; }
- (instancetype)initWithImage:(id)image
{
    if ((self = [super init]))
        _image = [image retain];
    return self;
}
- (instancetype)initWithImage:(id)image options:(NSDictionary *)options { return [self initWithImage:image]; }
- (CGRect)extent { return [_image respondsToSelector:@selector(extent)] ? [_image extent] : CGRectMake(INFINITY, INFINITY, 0, 0); }
- (void)dealloc
{
    [_image release];
    [super dealloc];
}
@end

@interface CIRenderDestination : NSObject
@end
@implementation CIRenderDestination
- (instancetype)initWithBitmapData:(void *)data width:(NSUInteger)width height:(NSUInteger)height bytesPerRow:(NSUInteger)bytesPerRow
                            format:(int)format
{
    return [super init];
}
- (instancetype)initWithIOSurface:(id)surface { return [super init]; }
- (instancetype)initWithPixelBuffer:(void *)pixelBuffer { return [super init]; }
@end

// a processor kernel subclass's apply fails, there is no Core Image pipeline to run it in
@interface CIImageProcessorKernel : NSObject
@end
@implementation CIImageProcessorKernel
+ (id)applyWithExtent:(CGRect)extent inputs:(NSArray *)inputs arguments:(NSDictionary *)args error:(NSError **)error
{
    if (error)
        *error = noKernels();
    return nil;
}
+ (int)outputFormat { return kCIFormatARGB8; }
+ (BOOL)synchronizeInputs { return YES; }
@end
