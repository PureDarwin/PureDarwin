/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSObject.h>
#import <Foundation/NSString.h>
#import <Foundation/NSObjCRuntime.h>
#import <objc/runtime.h>

@implementation NSObject (PureDarwinDescription)

+ (NSString *)description {
    return NSStringFromClass(self);
}

- (NSString *)description {
    return [NSString stringWithFormat:@"<%@: %p>",
                     NSStringFromClass([self class]), self];
}

@end

// the scripting comparisons (NSScriptWhoseTests.h), equality and ordering through -isEqual: and -compare:
@implementation NSObject (NSComparisonMethods)

- (BOOL)isEqualTo:(id)object {
    return [self isEqual:object];
}

- (BOOL)isNotEqualTo:(id)object {
    return ![self isEqual:object];
}

- (BOOL)isLessThan:(id)object {
    return [self respondsToSelector:@selector(compare:)] && (NSInteger)[(id)self compare:object] < 0;
}

- (BOOL)isGreaterThan:(id)object {
    return [self respondsToSelector:@selector(compare:)] && (NSInteger)[(id)self compare:object] > 0;
}

@end

// the class version archivers record, kept by the runtime
@implementation NSObject (NSClassVersion)

+ (NSInteger)version {
    return class_getVersion(self);
}

+ (void)setVersion:(NSInteger)version {
    class_setVersion(self, (int)version);
}

@end

// constants the rest of Foundation has no other home for, each the name its documentation gives
NSString *const NSAverageKeyValueOperator = @"@avg";
NSString *const NSCountKeyValueOperator = @"@count";
NSString *const NSDistinctUnionOfArraysKeyValueOperator = @"@distinctUnionOfArrays";
NSString *const NSDistinctUnionOfObjectsKeyValueOperator = @"@distinctUnionOfObjects";
NSString *const NSDistinctUnionOfSetsKeyValueOperator = @"@distinctUnionOfSets";
NSString *const NSMaximumKeyValueOperator = @"@max";
NSString *const NSMinimumKeyValueOperator = @"@min";
NSString *const NSSumKeyValueOperator = @"@sum";
NSString *const NSUnionOfArraysKeyValueOperator = @"@unionOfArrays";
NSString *const NSUnionOfObjectsKeyValueOperator = @"@unionOfObjects";
NSString *const NSUnionOfSetsKeyValueOperator = @"@unionOfSets";

NSString *const NSLocalizedFailureErrorKey = @"NSLocalizedFailure";
NSString *const NSStringEncodingErrorKey = @"NSStringEncodingErrorKey";
NSString *const NSURLErrorBackgroundTaskCancelledReasonKey = @"NSURLErrorBackgroundTaskCancelledReasonKey";
NSString *const NSUndoManagerDidCloseUndoGroupNotification = @"NSUndoManagerDidCloseUndoGroupNotification";
NSString *const NSStreamDataWrittenToMemoryStreamKey = @"kCFStreamPropertyDataWritten";
NSString *const NSExtensionPointName = @"NSExtensionPointName";
NSString *const NSLanguageIdentifierAttributeName = @"NSLanguage";

NSString *const NSMetadataQueryDidFinishGatheringNotification = @"NSMetadataQueryDidFinishGatheringNotification";
NSString *const NSMetadataQueryDidUpdateNotification = @"NSMetadataQueryDidUpdateNotification";
NSString *const NSMetadataQueryLocalComputerScope = @"NSMetadataQueryLocalComputerScope";
NSString *const NSMetadataItemFSNameKey = @"kMDItemFSName";

NSString *const NSLinguisticTagSchemeLexicalClass = @"LexicalClass";
NSString *const NSLinguisticTagSchemeLemma = @"Lemma";
NSString *const NSLinguisticTagNumber = @"Number";
NSString *const NSLinguisticTagDeterminer = @"Determiner";
NSString *const NSLinguisticTagParticle = @"Particle";
NSString *const NSLinguisticTagPreposition = @"Preposition";
NSString *const NSLinguisticTagConjunction = @"Conjunction";
NSString *const NSLinguisticTagInterjection = @"Interjection";
