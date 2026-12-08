// PDCoreSpotlight.h - the one CoreSpotlight class AppIntents names, declared for Swift
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface CSSearchableItemAttributeSet : NSObject <NSCopying>
- (instancetype)init;
@property (copy) NSString *_Nullable displayName;
@end

NS_ASSUME_NONNULL_END
