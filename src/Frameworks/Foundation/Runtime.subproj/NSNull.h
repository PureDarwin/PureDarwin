/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSNull_h
#define NSNull_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

NS_ASSUME_NONNULL_BEGIN


@interface NSNull : NSObject <NSCopying, NSSecureCoding>

+ (NSNull *)null;

@end


NS_ASSUME_NONNULL_END

#endif /* NSNull_h */
