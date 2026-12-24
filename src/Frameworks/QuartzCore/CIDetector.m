// CIDetector.m - feature detectors, which find nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// programs linked against older SDKs look for it in QuartzCore, CoreImage re-exports it
#import <Foundation/Foundation.h>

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
