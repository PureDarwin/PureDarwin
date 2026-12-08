// NSPasteboardItem.h - one item on a pasteboard, and the modern pasteboard reading and writing API
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <AppKit/NSPasteboard.h>

@class NSArray, NSData, NSString, NSDictionary, NSMutableDictionary, NSMutableArray;
@protocol NSPasteboardItemDataProvider;

typedef NS_OPTIONS(NSUInteger, NSPasteboardWritingOptions) {
    NSPasteboardWritingPromised = 1 << 9,
};

typedef NS_OPTIONS(NSUInteger, NSPasteboardReadingOptions) {
    NSPasteboardReadingAsData = 0,
    NSPasteboardReadingAsString = 1 << 0,
    NSPasteboardReadingAsPropertyList = 1 << 1,
    NSPasteboardReadingAsKeyedArchive = 1 << 2,
};

@protocol NSPasteboardWriting <NSObject>
- (NSArray<NSPasteboardType> *)writableTypesForPasteboard:(NSPasteboard *)pasteboard;
- (nullable id)pasteboardPropertyListForType:(NSPasteboardType)type;
@optional
- (NSPasteboardWritingOptions)writingOptionsForType:(NSPasteboardType)type pasteboard:(NSPasteboard *)pasteboard;
@end

@protocol NSPasteboardReading <NSObject>
+ (NSArray<NSPasteboardType> *)readableTypesForPasteboard:(NSPasteboard *)pasteboard;
- (nullable instancetype)initWithPasteboardPropertyList:(id)propertyList ofType:(NSPasteboardType)type;
@optional
+ (NSPasteboardReadingOptions)readingOptionsForType:(NSPasteboardType)type pasteboard:(NSPasteboard *)pasteboard;
@end

@interface NSPasteboardItem : NSObject <NSPasteboardWriting, NSPasteboardReading> {
    NSMutableDictionary *_values;
    NSMutableDictionary *_providers;
    NSMutableArray *_types;
}

@property(readonly, copy) NSArray<NSPasteboardType> *types;

- (nullable NSPasteboardType)availableTypeFromArray:(NSArray<NSPasteboardType> *)types NS_SWIFT_NAME(availableType(from:));
- (BOOL)setDataProvider:(id<NSPasteboardItemDataProvider>)dataProvider forTypes:(NSArray *)types;
- (BOOL)setData:(NSData *)data forType:(NSPasteboardType)type;
- (BOOL)setString:(NSString *)string forType:(NSPasteboardType)type;
- (BOOL)setPropertyList:(id)propertyList forType:(NSPasteboardType)type;
- (nullable NSData *)dataForType:(NSPasteboardType)type NS_SWIFT_NAME(data(forType:));
- (nullable NSString *)stringForType:(NSPasteboardType)type NS_SWIFT_NAME(string(forType:));
- (nullable id)propertyListForType:(NSPasteboardType)type NS_SWIFT_NAME(propertyList(forType:));

@end

@protocol NSPasteboardItemDataProvider <NSObject>
- (void)pasteboard:(NSPasteboard *)pasteboard item:(NSPasteboardItem *)item provideDataForType:(NSString *)type;
@optional
- (void)pasteboardFinishedWithDataProvider:(NSPasteboard *)pasteboard;
@end

@interface NSPasteboard (PasteboardItems)
@property(readonly, copy, nullable) NSArray<NSPasteboardItem *> *pasteboardItems;
- (BOOL)writeObjects:(NSArray *)objects;
- (NSArray *)readObjectsForClasses:(NSArray *)classArray options:(NSDictionary *)options;
- (BOOL)canReadObjectForClasses:(NSArray *)classArray options:(NSDictionary *)options;
- (BOOL)canReadItemWithDataConformingToTypes:(NSArray *)types;
@end
