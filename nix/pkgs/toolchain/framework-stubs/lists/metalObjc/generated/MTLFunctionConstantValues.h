// SPDX-License-Identifier: MPL-2.0

#ifndef _METAL_MTLFUNCTIONCONSTANTVALUES_H_
#define _METAL_MTLFUNCTIONCONSTANTVALUES_H_

#import <Foundation/Foundation.h>

#import <Metal/MTLDefines.h>

METAL_DECLARATIONS_BEGIN

// the types function constants can have, with Metal's numbering
typedef NS_ENUM(NSUInteger, MTLDataType) {
	MTLDataTypeNone = 0,
	MTLDataTypeStruct = 1,
	MTLDataTypeTexture = 58,
	MTLDataTypeSampler = 59,
	MTLDataTypePointer = 60,
	MTLDataTypeArray = 2,
	MTLDataTypeFloat = 3,
	MTLDataTypeFloat2 = 4,
	MTLDataTypeFloat3 = 5,
	MTLDataTypeFloat4 = 6,
	MTLDataTypeHalf = 16,
	MTLDataTypeHalf2 = 17,
	MTLDataTypeHalf3 = 18,
	MTLDataTypeHalf4 = 19,
	MTLDataTypeInt = 29,
	MTLDataTypeInt2 = 30,
	MTLDataTypeInt3 = 31,
	MTLDataTypeInt4 = 32,
	MTLDataTypeUInt = 33,
	MTLDataTypeUInt2 = 34,
	MTLDataTypeUInt3 = 35,
	MTLDataTypeUInt4 = 36,
	MTLDataTypeShort = 37,
	MTLDataTypeShort2 = 38,
	MTLDataTypeShort3 = 39,
	MTLDataTypeShort4 = 40,
	MTLDataTypeUShort = 41,
	MTLDataTypeUShort2 = 42,
	MTLDataTypeUShort3 = 43,
	MTLDataTypeUShort4 = 44,
	MTLDataTypeChar = 45,
	MTLDataTypeChar2 = 46,
	MTLDataTypeChar3 = 47,
	MTLDataTypeChar4 = 48,
	MTLDataTypeUChar = 49,
	MTLDataTypeUChar2 = 50,
	MTLDataTypeUChar3 = 51,
	MTLDataTypeUChar4 = 52,
	MTLDataTypeBool = 53,
	MTLDataTypeBool2 = 54,
	MTLDataTypeBool3 = 55,
	MTLDataTypeBool4 = 56,
	MTLDataTypeLong = 81,
	MTLDataTypeULong = 85,
};

// values for a function's [[function_constant]]s, by index or by name
@interface MTLFunctionConstantValues : NSObject <NSCopying>
- (void)setConstantValue: (const void*)value type: (MTLDataType)type atIndex: (NSUInteger)index;
- (void)setConstantValues: (const void*)values type: (MTLDataType)type withRange: (NSRange)range;
- (void)setConstantValue: (const void*)value type: (MTLDataType)type withName: (NSString*)name;
- (void)reset;
@end

METAL_DECLARATIONS_END

#endif // _METAL_MTLFUNCTIONCONSTANTVALUES_H_
