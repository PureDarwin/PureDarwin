/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSValueTransformer.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSNull.h>
#import <Foundation/NSData.h>
#import <Foundation/NSArchiver.h>
#import <Foundation/NSKeyedArchiver.h>
#import <Foundation/NSKeyedUnarchiver.h>

NSValueTransformerName const NSNegateBooleanTransformerName = @"NSNegateBoolean";
NSValueTransformerName const NSIsNilTransformerName = @"NSIsNil";
NSValueTransformerName const NSIsNotNilTransformerName = @"NSIsNotNil";
NSValueTransformerName const NSUnarchiveFromDataTransformerName = @"NSUnarchiveFromData";
NSValueTransformerName const NSKeyedUnarchiveFromDataTransformerName = @"NSKeyedUnarchiveFromData";

static NSMutableDictionary *transformers(void) {
    static NSMutableDictionary *shared = nil;

    if (shared == nil) {
        shared = [[NSMutableDictionary alloc] init];
    }
    return shared;
}

@interface NSNegateBooleanTransformer : NSValueTransformer
@end

@implementation NSNegateBooleanTransformer

+ (BOOL)allowsReverseTransformation {
    return YES;
}

- (id)transformedValue:(id)value {
    return [NSNumber numberWithBool:![value boolValue]];
}

- (id)reverseTransformedValue:(id)value {
    return [self transformedValue:value];
}

@end

@interface NSIsNilTransformer : NSValueTransformer
@end

@implementation NSIsNilTransformer

- (id)transformedValue:(id)value {
    BOOL isNil = (value == nil || value == (id)[NSNull null]);

    return [NSNumber numberWithBool:isNil];
}

@end

@interface NSIsNotNilTransformer : NSValueTransformer
@end

@implementation NSIsNotNilTransformer

- (id)transformedValue:(id)value {
    BOOL isNil = (value == nil || value == (id)[NSNull null]);

    return [NSNumber numberWithBool:!isNil];
}

@end

// an archive in an NSData becomes the object in it, and an object its archive
@interface NSKeyedUnarchiveFromDataTransformer : NSValueTransformer
@end

@implementation NSKeyedUnarchiveFromDataTransformer

+ (BOOL)allowsReverseTransformation {
    return YES;
}

- (id)transformedValue:(id)value {
    return [value isKindOfClass:[NSData class]] ? [NSKeyedUnarchiver unarchiveObjectWithData:value] : nil;
}

- (id)reverseTransformedValue:(id)value {
    return value != nil ? [NSKeyedArchiver archivedDataWithRootObject:value] : nil;
}

@end

@interface NSUnarchiveFromDataTransformer : NSValueTransformer
@end

@implementation NSUnarchiveFromDataTransformer

+ (BOOL)allowsReverseTransformation {
    return YES;
}

- (id)transformedValue:(id)value {
    return [value isKindOfClass:[NSData class]] ? [NSUnarchiver unarchiveObjectWithData:value] : nil;
}

- (id)reverseTransformedValue:(id)value {
    return value != nil ? [NSArchiver archivedDataWithRootObject:value] : nil;
}

@end

@implementation NSValueTransformer

+ (void)initialize {
    if (self != [NSValueTransformer class]) {
        return;
    }
    /* The transformers Cocoa registers by default. */
    [self setValueTransformer:[[[NSNegateBooleanTransformer alloc] init] autorelease]
                      forName:NSNegateBooleanTransformerName];
    [self setValueTransformer:[[[NSIsNilTransformer alloc] init] autorelease]
                      forName:NSIsNilTransformerName];
    [self setValueTransformer:[[[NSIsNotNilTransformer alloc] init] autorelease]
                      forName:NSIsNotNilTransformerName];
    [self setValueTransformer:[[[NSUnarchiveFromDataTransformer alloc] init] autorelease]
                      forName:NSUnarchiveFromDataTransformerName];
    [self setValueTransformer:[[[NSKeyedUnarchiveFromDataTransformer alloc] init] autorelease]
                      forName:NSKeyedUnarchiveFromDataTransformerName];
}

+ (void)setValueTransformer:(NSValueTransformer *)transformer
                    forName:(NSValueTransformerName)name {
    if (transformer == nil) {
        [transformers() removeObjectForKey:name];
    } else {
        [transformers() setObject:transformer forKey:name];
    }
}

+ (NSValueTransformer *)valueTransformerForName:(NSValueTransformerName)name {
    return [transformers() objectForKey:name];
}

+ (NSArray *)valueTransformerNames {
    return [transformers() allKeys];
}

+ (Class)transformedValueClass {
    return [NSObject class];
}

+ (BOOL)allowsReverseTransformation {
    return NO;
}

- (id)transformedValue:(id)value {
    return value;
}

- (id)reverseTransformedValue:(id)value {
    return [self transformedValue:value];
}

@end
