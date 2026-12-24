/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSDataDetector_h
#define NSDataDetector_h

#import <Foundation/NSRegularExpression.h>

@class NSArray, NSError;

NS_ASSUME_NONNULL_BEGIN

// finds dates, addresses, links, phone numbers and flights in natural language text
@interface NSDataDetector : NSRegularExpression {
    NSTextCheckingTypes _types;
}

+ (nullable NSDataDetector *)dataDetectorWithTypes:(NSTextCheckingTypes)checkingTypes error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initWithTypes:(NSTextCheckingTypes)checkingTypes error:(NSError * _Nullable * _Nullable)error;

@property (readonly) NSTextCheckingTypes checkingTypes;

@end

NS_ASSUME_NONNULL_END

#endif /* NSDataDetector_h */
