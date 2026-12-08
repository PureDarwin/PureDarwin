// CoreML.m - model loading with no inference engine: models fail to load, compute devices list empty
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

static NSError *unsupported(void)
{
    return [NSError errorWithDomain:@"com.apple.CoreML" code:0
                           userInfo:@{ NSLocalizedDescriptionKey: @"no machine learning runtime on this system" }];
}

@interface MLModelConfiguration : NSObject <NSCopying>
@end
@implementation MLModelConfiguration
- (id)copyWithZone:(NSZone *)zone { return [[MLModelConfiguration alloc] init]; }
- (NSInteger)computeUnits { return 0; }
- (void)setComputeUnits:(NSInteger)units { }
@end

@interface MLModel : NSObject
@end
@implementation MLModel
+ (instancetype)modelWithContentsOfURL:(NSURL *)url error:(NSError **)error
{
    if (error)
        *error = unsupported();
    return nil;
}
+ (instancetype)modelWithContentsOfURL:(NSURL *)url configuration:(id)config error:(NSError **)error
{
    return [self modelWithContentsOfURL:url error:error];
}
+ (void)loadContentsOfURL:(NSURL *)url configuration:(id)config completionHandler:(void (^)(id, NSError *))handler
{
    handler(nil, unsupported());
}
+ (NSURL *)compileModelAtURL:(NSURL *)url error:(NSError **)error
{
    if (error)
        *error = unsupported();
    return nil;
}
+ (NSArray *)availableComputeDevices { return @[]; }
- (id)predictionFromFeatures:(id)input error:(NSError **)error { return [self predictionFromFeatures:input options:nil error:error]; }
- (id)predictionFromFeatures:(id)input options:(id)options error:(NSError **)error
{
    if (error)
        *error = unsupported();
    return nil;
}
@end

@interface MLComputePlan : NSObject
@end
@implementation MLComputePlan
+ (void)loadContentsOfURL:(NSURL *)url configuration:(id)config completionHandler:(void (^)(id, NSError *))handler
{
    handler(nil, unsupported());
}
@end

@interface MLCPUComputeDevice : NSObject
@end
@implementation MLCPUComputeDevice
@end
@interface MLGPUComputeDevice : NSObject
@end
@implementation MLGPUComputeDevice
@end
@interface MLNeuralEngineComputeDevice : NSObject
@end
@implementation MLNeuralEngineComputeDevice
@end

@interface MLPredictionOptions : NSObject
@end
@implementation MLPredictionOptions
@end

@interface MLFeatureValue : NSObject
@end
@implementation MLFeatureValue
+ (instancetype)featureValueWithMultiArray:(id)array { return [[[self alloc] init] autorelease]; }
- (id)multiArrayValue { return nil; }
@end

@interface MLMultiArray : NSObject
@end
@implementation MLMultiArray
- (instancetype)initWithShape:(NSArray *)shape dataType:(NSInteger)type error:(NSError **)error
{
    [self release];
    if (error)
        *error = unsupported();
    return nil;
}
@end
