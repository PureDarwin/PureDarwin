// UTType.h - uniform type identifiers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT NSString *const UTTagClassFilenameExtension;
FOUNDATION_EXPORT NSString *const UTTagClassMIMEType;

// Swift sees the value type UTType from the Swift module, this class bridges to it
__attribute__((swift_bridge("UTType"))) NS_SWIFT_NAME(_UTTypeObjC)
@interface UTType : NSObject <NSCopying, NSCoding>

+ (nullable instancetype)typeWithIdentifier:(NSString *)identifier NS_SWIFT_NAME(init(_:));
+ (instancetype)exportedTypeWithIdentifier:(NSString *)identifier NS_SWIFT_NAME(init(exportedAs:));
+ (instancetype)exportedTypeWithIdentifier:(NSString *)identifier conformingToType:(UTType *)parentType NS_SWIFT_NAME(init(exportedAs:conformingTo:));
+ (instancetype)importedTypeWithIdentifier:(NSString *)identifier NS_SWIFT_NAME(init(importedAs:));
+ (instancetype)importedTypeWithIdentifier:(NSString *)identifier conformingToType:(UTType *)parentType NS_SWIFT_NAME(init(importedAs:conformingTo:));
+ (nullable instancetype)typeWithFilenameExtension:(NSString *)filenameExtension NS_SWIFT_NAME(init(filenameExtension:));
+ (nullable instancetype)typeWithFilenameExtension:(NSString *)filenameExtension conformingToType:(UTType *)supertype NS_SWIFT_NAME(init(filenameExtension:conformingTo:));
+ (nullable instancetype)typeWithMIMEType:(NSString *)mimeType NS_SWIFT_NAME(init(mimeType:));
+ (nullable instancetype)typeWithMIMEType:(NSString *)mimeType conformingToType:(UTType *)supertype NS_SWIFT_NAME(init(mimeType:conformingTo:));
+ (nullable instancetype)typeWithTag:(NSString *)tag tagClass:(NSString *)tagClass conformingToType:(nullable UTType *)supertype NS_SWIFT_NAME(init(tag:tagClass:conformingTo:));
+ (NSArray<UTType *> *)typesWithTag:(NSString *)tag tagClass:(NSString *)tagClass conformingToType:(nullable UTType *)supertype NS_SWIFT_NAME(types(tag:tagClass:conformingTo:));

@property (readonly, copy) NSString *identifier;
@property (readonly, copy, nullable) NSString *preferredFilenameExtension;
@property (readonly, copy, nullable) NSString *preferredMIMEType;
@property (readonly, copy, nullable) NSString *localizedDescription;
@property (readonly, copy) NSDictionary *tags;
@property (readonly, copy) NSSet *supertypes;
@property (readonly, getter=isDeclared) BOOL declared;
@property (readonly, getter=isDynamic) BOOL dynamic;
@property (readonly, getter=isPublicType) BOOL publicType;

- (BOOL)conformsToType:(UTType *)type NS_SWIFT_NAME(conforms(to:));
- (BOOL)isSubtypeOfType:(UTType *)type NS_SWIFT_NAME(isSubtype(of:));
- (BOOL)isSupertypeOfType:(UTType *)type NS_SWIFT_NAME(isSupertype(of:));

@end

NS_ASSUME_NONNULL_END

#define UT_TYPES(X) \
    X(Item, "public.item") X(Content, "public.content") X(CompositeContent, "public.composite-content") \
    X(Data, "public.data") X(Directory, "public.directory") X(Folder, "public.folder") \
    X(Volume, "public.volume") X(Package, "com.apple.package") X(Bundle, "com.apple.bundle") \
    X(ApplicationBundle, "com.apple.application-bundle") X(Executable, "public.executable") \
    X(Text, "public.text") X(PlainText, "public.plain-text") X(UTF8PlainText, "public.utf8-plain-text") \
    X(UTF16PlainText, "public.utf16-plain-text") X(UTF16ExternalPlainText, "public.utf16-external-plain-text") \
    X(RTF, "public.rtf") X(RTFD, "com.apple.rtfd") X(FlatRTFD, "com.apple.flat-rtfd") X(WebArchive, "com.apple.webarchive") X(HTML, "public.html") X(XML, "public.xml") X(SourceCode, "public.source-code") \
    X(JSON, "public.json") X(VCard, "public.vcard") X(Contact, "public.contact") X(PropertyList, "com.apple.property-list") X(XMLPropertyList, "com.apple.xml-property-list") \
    X(BinaryPropertyList, "com.apple.binary-property-list") X(PDF, "com.adobe.pdf") X(URL, "public.url") X(InternetLocation, "com.apple.internet-location") \
    X(InternetShortcut, "com.microsoft.internet-shortcut") \
    X(FileURL, "public.file-url") X(Image, "public.image") X(PNG, "public.png") X(JPEG, "public.jpeg") \
    X(GIF, "com.compuserve.gif") X(TIFF, "public.tiff") X(BMP, "com.microsoft.bmp") X(ICNS, "com.apple.icns") \
    X(SVG, "public.svg-image") X(HEIC, "public.heic") X(AudiovisualContent, "public.audiovisual-content") \
    X(Movie, "public.movie") X(Video, "public.video") X(Audio, "public.audio") \
    X(QuickTimeMovie, "com.apple.quicktime-movie") X(MPEG4Movie, "public.mpeg-4") \
    X(MPEG4Audio, "public.mpeg-4-audio") X(MP3, "public.mp3") X(WAV, "com.microsoft.waveform-audio") \
    X(Archive, "public.archive") X(ZIP, "public.zip-archive") X(GZIP, "org.gnu.gnu-zip-archive") \
    X(Font, "public.font") X(Log, "public.log") X(USD, "com.pixar.universal-scene-description") \
    X(ThreeDContent, "public.3d-content") X(Resolvable, "com.apple.resolvable") X(WebP, "org.webmproject.webp") \
    X(ICO, "com.microsoft.ico") X(Script, "public.script") X(ShellScript, "public.shell-script") X(PythonScript, "public.python-script")

// the framework fills these in as it loads, so only users see them as constant
#ifdef UT_BUILDING
#define UT_DECLARE(name, identifier) FOUNDATION_EXPORT UTType *UTType##name;
#else
#define UT_DECLARE(name, identifier) FOUNDATION_EXPORT UTType *const UTType##name;
#endif
UT_TYPES(UT_DECLARE)
#undef UT_DECLARE
