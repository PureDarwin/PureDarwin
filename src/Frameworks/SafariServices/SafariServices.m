// SafariServices.m - no app claims universal links here
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface SFUniversalLink : NSObject
@end

@implementation SFUniversalLink
- (instancetype)initWithWebpageURL:(NSURL *)url
{
    [self release];
    return nil;
}
- (NSURL *)webpageURL { return nil; }
- (NSURL *)applicationURL { return nil; }
- (BOOL)isEnabled { return NO; }
@end
