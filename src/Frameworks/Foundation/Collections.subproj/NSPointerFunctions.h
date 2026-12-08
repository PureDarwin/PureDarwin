/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSPointerFunctions_h
#define NSPointerFunctions_h

#import <Foundation/NSObjCRuntime.h>

NS_ASSUME_NONNULL_BEGIN


/* Memory and personality bits that choose how a map table, hash table or
 * pointer array treats what it stores. */
typedef NS_OPTIONS(NSUInteger, NSPointerFunctionsOptions) {
    NSPointerFunctionsStrongMemory = 0UL << 0,
    NSPointerFunctionsOpaqueMemory = 2UL << 0,
    NSPointerFunctionsMallocMemory = 3UL << 0,
    NSPointerFunctionsMachVirtualMemory = 4UL << 0,
    NSPointerFunctionsWeakMemory = 5UL << 0,
    NSPointerFunctionsObjectPersonality = 0UL << 8,
    NSPointerFunctionsOpaquePersonality = 1UL << 8,
    NSPointerFunctionsObjectPointerPersonality = 2UL << 8,
    NSPointerFunctionsCStringPersonality = 3UL << 8,
    NSPointerFunctionsStructPersonality = 4UL << 8,
    NSPointerFunctionsIntegerPersonality = 5UL << 8,
    NSPointerFunctionsCopyIn = 1UL << 16,
};


NS_ASSUME_NONNULL_END

#endif /* NSPointerFunctions_h */
