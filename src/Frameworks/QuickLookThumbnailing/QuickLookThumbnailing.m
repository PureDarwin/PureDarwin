// QuickLookThumbnailing.m - thumbnail requests with no generators behind them: every request fails as not generated
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// there are no Quick Look generators here, so a request is held and completes with QLThumbnailErrorGenerationFailed
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <CoreGraphics/CoreGraphics.h>

NSString *const QLThumbnailErrorDomain = @"QLThumbnailErrorDomain";
enum { QLThumbnailErrorGenerationFailed = 0 };

@interface QLThumbnailGenerationRequest : NSObject {
    NSURL *_fileURL;
    NSSize _size;
    CGFloat _scale;
    NSUInteger _types;
}
@end

@implementation QLThumbnailGenerationRequest
- (instancetype)initWithFileAtURL:(NSURL *)url size:(NSSize)size scale:(CGFloat)scale representationTypes:(NSUInteger)types
{
    if ((self = [super init])) {
        _fileURL = [url copy];
        _size = size;
        _scale = scale;
        _types = types;
    }
    return self;
}
- (void)dealloc { [_fileURL release]; [super dealloc]; }
- (NSURL *)fileURL { return _fileURL; }
- (NSSize)size { return _size; }
- (CGFloat)scale { return _scale; }
- (NSUInteger)representationTypes { return _types; }
@end

@interface QLThumbnailGenerator : NSObject
@end

@implementation QLThumbnailGenerator
+ (instancetype)sharedGenerator
{
    static QLThumbnailGenerator *g;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ g = [[QLThumbnailGenerator alloc] init]; });
    return g;
}

static NSError *failure(void)
{
    return [NSError errorWithDomain:QLThumbnailErrorDomain code:QLThumbnailErrorGenerationFailed
                           userInfo:@{ NSLocalizedDescriptionKey : @"No thumbnail generator is available." }];
}

- (void)generateBestRepresentationForRequest:(QLThumbnailGenerationRequest *)request completionHandler:(void (^)(id, NSError *))handler
{
    NSError *e = failure();
    void (^h)(id, NSError *) = [handler copy];
    dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(nil, e); [h release]; });
}

- (void)generateRepresentationsForRequest:(QLThumbnailGenerationRequest *)request
                            updateHandler:(void (^)(id, NSUInteger, NSError *))handler
{
    NSError *e = failure();
    void (^h)(id, NSUInteger, NSError *) = [handler copy];
    dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(nil, 0, e); [h release]; });
}

- (void)cancelRequest:(QLThumbnailGenerationRequest *)request { }
@end

// a generated thumbnail; the generator here fails every request, so none is ever handed out with an image
@interface QLThumbnailRepresentation : NSObject
@end
@implementation QLThumbnailRepresentation
- (NSInteger)type { return 0; }
- (CGImageRef)CGImage { return NULL; }
- (id)NSImage { return nil; }
- (CGRect)contentRect { return CGRectMake(0, 0, 0, 0); }
@end
