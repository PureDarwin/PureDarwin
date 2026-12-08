// Vision.m - image requests with no recognition models on this system
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// performing a request fails with VNErrorDomain's unsupported-request error, the results stay empty

#import <Foundation/Foundation.h>
#include <CoreGraphics/CoreGraphics.h>

NSString *const VNErrorDomain = @"com.apple.Vision";

enum { VNErrorUnsupportedRequest = 6 };

typedef NS_ENUM(NSInteger, VNRequestTextRecognitionLevel) {
    VNRequestTextRecognitionLevelAccurate = 0,
    VNRequestTextRecognitionLevelFast = 1,
};

@interface VNRequest : NSObject {
    void (^_completion)(VNRequest *, NSError *);
}
@end

@implementation VNRequest

- (instancetype)initWithCompletionHandler:(void (^)(VNRequest *request, NSError *error))handler
{
    if ((self = [super init]))
        _completion = [handler copy];
    return self;
}

- (void)dealloc
{
    [_completion release];
    [super dealloc];
}

- (NSArray *)results { return nil; }
- (void (^)(VNRequest *, NSError *))completionHandler { return _completion; }
- (NSUInteger)revision { return 1; }
- (void)setRevision:(NSUInteger)revision { }
- (BOOL)preferBackgroundProcessing { return NO; }
- (void)setPreferBackgroundProcessing:(BOOL)prefer { }
- (void)cancel { }

@end

@interface VNImageBasedRequest : VNRequest
@end

@implementation VNImageBasedRequest
@end

@interface VNRecognizeTextRequest : VNImageBasedRequest {
    VNRequestTextRecognitionLevel _level;
    NSArray *_languages;
    BOOL _correction;
}
@end

@implementation VNRecognizeTextRequest

+ (NSArray *)supportedRecognitionLanguagesForTextRecognitionLevel:(VNRequestTextRecognitionLevel)level
                                                         revision:(NSUInteger)revision error:(NSError **)error
{
    return @[];
}

- (void)dealloc
{
    [_languages release];
    [super dealloc];
}

- (NSArray *)supportedRecognitionLanguagesAndReturnError:(NSError **)error { return @[]; }
- (VNRequestTextRecognitionLevel)recognitionLevel { return _level; }
- (void)setRecognitionLevel:(VNRequestTextRecognitionLevel)level { _level = level; }
- (NSArray *)recognitionLanguages { return _languages ? _languages : @[]; }
- (void)setRecognitionLanguages:(NSArray *)languages
{
    [_languages autorelease];
    _languages = [languages copy];
}
- (BOOL)usesLanguageCorrection { return _correction; }
- (void)setUsesLanguageCorrection:(BOOL)correction { _correction = correction; }
- (BOOL)automaticallyDetectsLanguage { return NO; }
- (void)setAutomaticallyDetectsLanguage:(BOOL)detects { }
- (float)minimumTextHeight { return 0; }
- (void)setMinimumTextHeight:(float)height { }

@end

@interface VNImageRequestHandler : NSObject
@end

@implementation VNImageRequestHandler

- (instancetype)initWithCGImage:(void *)image options:(NSDictionary *)options { return [super init]; }
- (instancetype)initWithCGImage:(void *)image orientation:(uint32_t)orientation options:(NSDictionary *)options { return [super init]; }
- (instancetype)initWithCVPixelBuffer:(void *)pixelBuffer options:(NSDictionary *)options { return [super init]; }
- (instancetype)initWithData:(NSData *)data options:(NSDictionary *)options { return [super init]; }
- (instancetype)initWithURL:(NSURL *)url options:(NSDictionary *)options { return [super init]; }

- (BOOL)performRequests:(NSArray *)requests error:(NSError **)outError
{
    NSError *error = [NSError errorWithDomain:VNErrorDomain code:VNErrorUnsupportedRequest
                                     userInfo:@{ NSLocalizedDescriptionKey : @"No Vision request is supported on this system." }];
    for (VNRequest *r in requests) {
        if ([r completionHandler])
            [r completionHandler](r, error);
    }
    if (outError)
        *outError = error;
    return NO;
}

@end

// barcode and face landmark requests, run like the text one: no results
NSString *const VNBarcodeSymbologyAztec = @"VNBarcodeSymbologyAztec";
NSString *const VNBarcodeSymbologyCode128 = @"VNBarcodeSymbologyCode128";
NSString *const VNBarcodeSymbologyCode39 = @"VNBarcodeSymbologyCode39";
NSString *const VNBarcodeSymbologyCode39Checksum = @"VNBarcodeSymbologyCode39Checksum";
NSString *const VNBarcodeSymbologyCode39FullASCII = @"VNBarcodeSymbologyCode39FullASCII";
NSString *const VNBarcodeSymbologyCode39FullASCIIChecksum = @"VNBarcodeSymbologyCode39FullASCIIChecksum";
NSString *const VNBarcodeSymbologyCode93 = @"VNBarcodeSymbologyCode93";
NSString *const VNBarcodeSymbologyCode93i = @"VNBarcodeSymbologyCode93i";
NSString *const VNBarcodeSymbologyDataMatrix = @"VNBarcodeSymbologyDataMatrix";
NSString *const VNBarcodeSymbologyEAN13 = @"VNBarcodeSymbologyEAN13";
NSString *const VNBarcodeSymbologyEAN8 = @"VNBarcodeSymbologyEAN8";
NSString *const VNBarcodeSymbologyI2of5 = @"VNBarcodeSymbologyI2of5";
NSString *const VNBarcodeSymbologyI2of5Checksum = @"VNBarcodeSymbologyI2of5Checksum";
NSString *const VNBarcodeSymbologyITF14 = @"VNBarcodeSymbologyITF14";
NSString *const VNBarcodeSymbologyPDF417 = @"VNBarcodeSymbologyPDF417";
NSString *const VNBarcodeSymbologyQR = @"VNBarcodeSymbologyQR";
NSString *const VNBarcodeSymbologyUPCE = @"VNBarcodeSymbologyUPCE";

@interface VNDetectBarcodesRequest : VNImageBasedRequest
@end
@implementation VNDetectBarcodesRequest
+ (NSArray *)supportedSymbologies { return @[]; }
- (NSArray *)supportedSymbologiesAndReturnError:(NSError **)error { return @[]; }
- (NSArray *)symbologies { return @[]; }
- (void)setSymbologies:(NSArray *)symbologies { }
@end

@interface VNDetectFaceLandmarksRequest : VNImageBasedRequest
@end
@implementation VNDetectFaceLandmarksRequest
@end

// a rectangle in 0..1 image coordinates scaled to pixels
CGRect VNImageRectForNormalizedRect(CGRect normalizedRect, size_t imageWidth, size_t imageHeight)
{
    return CGRectMake(normalizedRect.origin.x * imageWidth, normalizedRect.origin.y * imageHeight,
                      normalizedRect.size.width * imageWidth, normalizedRect.size.height * imageHeight);
}

@interface VNGenerateObjectnessBasedSaliencyImageRequest : VNImageBasedRequest
@end
@implementation VNGenerateObjectnessBasedSaliencyImageRequest
@end
