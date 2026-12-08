// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>

NSString *const PKInstallErrorDomain = @"PKInstallErrorDomain";

@interface PKBundleComponentVersion : NSObject
@end
@implementation PKBundleComponentVersion
@end

@interface PKInstallClient : NSObject
@end
@implementation PKInstallClient
@end

@interface PKInstallRequest : NSObject
@end
@implementation PKInstallRequest
@end

@interface PKPackage : NSObject {
    NSString *_path;
}
@end
@implementation PKPackage
- (instancetype)initWithURL:(NSURL *)url {
    if ((self = [super init]))
        _path = [[url path] copy];
    return self;
}
- (void)dealloc {
    [_path release];
    [super dealloc];
}
@end

@interface PKPackageSpecifier : NSObject
@end
@implementation PKPackageSpecifier
@end
