/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/Foundation.h>
#import <AppKit/AppKitExport.h>

NS_ASSUME_NONNULL_BEGIN


APPKIT_EXPORT NSString *const NSPasteboardNameFind;
APPKIT_EXPORT NSString *const NSPasteboardNameDrag;
typedef NSString *NSPasteboardType NS_TYPED_EXTENSIBLE_ENUM NS_SWIFT_NAME(NSPasteboard.PasteboardType);

APPKIT_EXPORT NSPasteboardType const NSPasteboardTypePNG NS_SWIFT_NAME(NSPasteboard.PasteboardType.png);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeSound NS_SWIFT_NAME(NSPasteboard.PasteboardType.sound);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeMultipleTextSelection NS_SWIFT_NAME(NSPasteboard.PasteboardType.multipleTextSelection);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeTextFinderOptions NS_SWIFT_NAME(NSPasteboard.PasteboardType.textFinderOptions);
APPKIT_EXPORT NSString *const NSHTMLPboardType;

// New Pasteboard Types (added in 10.6) and interchangeable with the old pasteboard types in Cocotron
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeString NS_SWIFT_NAME(NSPasteboard.PasteboardType.string);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeFileURL NS_SWIFT_NAME(NSPasteboard.PasteboardType.fileURL);
// the options of -readObjectsForClasses:options:
APPKIT_EXPORT NSString *const NSPasteboardURLReadingFileURLsOnlyKey;
APPKIT_EXPORT NSString *const NSPasteboardURLReadingContentsConformToTypesKey;
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeURL NS_SWIFT_NAME(NSPasteboard.PasteboardType.URL);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypePDF NS_SWIFT_NAME(NSPasteboard.PasteboardType.pdf);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeTIFF NS_SWIFT_NAME(NSPasteboard.PasteboardType.tiff);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeRTF NS_SWIFT_NAME(NSPasteboard.PasteboardType.rtf);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeRTFD NS_SWIFT_NAME(NSPasteboard.PasteboardType.rtfd);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeHTML NS_SWIFT_NAME(NSPasteboard.PasteboardType.html);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeTabularText NS_SWIFT_NAME(NSPasteboard.PasteboardType.tabularText);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeFont NS_SWIFT_NAME(NSPasteboard.PasteboardType.font);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeRuler NS_SWIFT_NAME(NSPasteboard.PasteboardType.ruler);
APPKIT_EXPORT NSPasteboardType const NSPasteboardTypeColor NS_SWIFT_NAME(NSPasteboard.PasteboardType.color);

// Old Pasteboard Types
APPKIT_EXPORT NSString *const NSColorPboardType;
APPKIT_EXPORT NSString *const NSFileContentsPboardType;
APPKIT_EXPORT NSString *const NSFilenamesPboardType;
APPKIT_EXPORT NSString *const NSFontPboardType;
APPKIT_EXPORT NSString *const NSInkTextPboardType;
APPKIT_EXPORT NSString *const NSMultipleTextSelectionPboardType;
APPKIT_EXPORT NSString *const NSPDFPboardType;
APPKIT_EXPORT NSString *const NSPICTPboardType;
APPKIT_EXPORT NSString *const NSPostScriptPboardType;
APPKIT_EXPORT NSString *const NSRTFDPboardType;
APPKIT_EXPORT NSString *const NSRTFPboardType;
APPKIT_EXPORT NSString *const NSRulerPboardType;
APPKIT_EXPORT NSString *const NSStringPboardType;
APPKIT_EXPORT NSString *const NSTabularTextPboardType;
APPKIT_EXPORT NSString *const NSTIFFPboardType;
APPKIT_EXPORT NSString *const NSURLPboardType;

APPKIT_EXPORT NSString *const NSDragPboard;
APPKIT_EXPORT NSString *const NSFindPboard;
APPKIT_EXPORT NSString *const NSFontPboard;
APPKIT_EXPORT NSString *const NSGeneralPboard;
APPKIT_EXPORT NSString *const NSRulerPboard;

@interface NSPasteboard : NSObject {
    NSString *_name;
    NSMutableDictionary *_items;   /* type -> NSData */
    NSMutableArray *_types;        /* declared order */
    id _owner;                     /* provides data lazily, not retained */
    NSInteger _changeCount;
    // the general pasteboard mirrors the compositor's selection when another client owns it
    NSUInteger _systemGeneration;
    BOOL _systemBacked;
    NSMutableDictionary *_systemMimeTypes; // type -> MIME type to read it as
    // a drag from another client fills this board, its bytes come from the drag offer
    BOOL _dragBacked;
}

+ (NSPasteboard *)generalPasteboard;
+ (NSPasteboard *)pasteboardWithName:(NSString *)name;

- (NSString *)name;
- (NSInteger)changeCount;

- (nullable NSArray<NSPasteboardType> *)types;
- (nullable NSPasteboardType)availableTypeFromArray:(NSArray<NSPasteboardType> *)types NS_SWIFT_NAME(availableType(from:));

- (nullable NSData *)dataForType:(NSPasteboardType)type NS_SWIFT_NAME(data(forType:));
- (nullable NSString *)stringForType:(NSPasteboardType)type NS_SWIFT_NAME(string(forType:));
- (nullable id)propertyListForType:(NSPasteboardType)type NS_SWIFT_NAME(propertyList(forType:));

- (NSInteger)clearContents;
- (NSInteger)declareTypes:(NSArray *)types owner:(id)owner;
- (NSInteger)addTypes:(NSArray *)types owner:(id)owner;

- (BOOL)setData:(nullable NSData *)data forType:(NSPasteboardType)type;
- (BOOL)setString:(NSString *)string forType:(NSPasteboardType)type;
- (BOOL)setPropertyList:(id)plist forType:(NSPasteboardType)type;

@end

@interface NSObject (NSPasteboard)
- (void)pasteboard:(NSPasteboard *)sender provideDataForType:(NSString *)type;
- (void)pasteboardChangedOwner:(NSPasteboard *)sender;
@end


NS_ASSUME_NONNULL_END
