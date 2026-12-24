/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSListFormatter_h
#define NSListFormatter_h

#import <Foundation/NSFormatter.h>

@class NSArray<ObjectType>, NSLocale;

NS_ASSUME_NONNULL_BEGIN

// joins items the way a language writes a list, "a, b, and c" in American English
@interface NSListFormatter : NSFormatter {
    NSLocale *_locale;
    NSFormatter *_itemFormatter;
}

+ (NSString *)localizedStringByJoiningStrings:(NSArray<NSString *> *)strings;
- (nullable NSString *)stringFromItems:(NSArray *)items;

@property (null_resettable, copy) NSLocale *locale;
@property (nullable, copy) NSFormatter *itemFormatter;

@end

NS_ASSUME_NONNULL_END

#endif /* NSListFormatter_h */
