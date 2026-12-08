/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSThread_Private_h
#define NSThread_Private_h

#import <Foundation/NSThread.h>

NS_ASSUME_NONNULL_BEGIN




@interface NSThread (Private)
- (NSMutableDictionary *)sharedDictionary;
@end


NS_ASSUME_NONNULL_END

#endif /* NSThread_Private_h */
