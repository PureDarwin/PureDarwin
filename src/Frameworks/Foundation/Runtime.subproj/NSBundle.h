/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSBundle_h
#define NSBundle_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

@class NSArray, NSDictionary, NSString, NSURL, NSError;

NS_ASSUME_NONNULL_BEGIN


@interface NSBundle : NSObject

+ (NSBundle *)mainBundle;
+ (nullable NSBundle *)bundleWithPath:(NSString *)path;
+ (NSBundle *)bundleWithURL:(NSURL *)url;
+ (NSBundle *)bundleForClass:(Class)aClass;
+ (NSArray *)allBundles;
+ (NSArray *)allFrameworks;

- (nullable instancetype)initWithPath:(NSString *)path;
- (instancetype)initWithURL:(NSURL *)url;

- (NSString *)bundlePath;
- (NSURL *)bundleURL;
- (nullable NSString *)bundleIdentifier;
- (nullable NSString *)executablePath;
- (NSURL *)executableURL;
- (nullable NSArray *)executableArchitectures;
- (nullable NSString *)resourcePath;
- (NSString *)builtInPlugInsPath;
- (NSString *)pathForAuxiliaryExecutable:(NSString *)executableName;
- (NSURL *)URLForAuxiliaryExecutable:(NSString *)executableName;
- (NSString *)privateFrameworksPath;
- (NSString *)sharedFrameworksPath;
- (NSString *)sharedSupportPath;
- (NSURL *)resourceURL;
- (nullable NSURL *)sharedSupportURL;
- (nullable NSURL *)appStoreReceiptURL;
- (nullable NSDictionary *)infoDictionary;
- (nullable id)objectForInfoDictionaryKey:(NSString *)key;
- (NSDictionary *)localizedInfoDictionary;
+ (nullable NSBundle *)bundleWithIdentifier:(NSString *)identifier;

- (nullable NSURL *)URLForResource:(NSString *)name withExtension:(NSString *)extension subdirectory:(NSString *)subpath
             localization:(NSString *)localizationName;
@property (readonly, copy) NSArray *localizations;
@property (readonly, copy) NSArray *preferredLocalizations;
+ (NSArray *)preferredLocalizationsFromArray:(NSArray *)localizationsArray;
+ (NSArray *)preferredLocalizationsFromArray:(NSArray *)localizationsArray
                                          forPreferences:(NSArray *)preferencesArray;
- (nullable NSString *)pathForResource:(NSString *)name ofType:(NSString *)extension;
- (nullable NSURL *)URLForResource:(NSString *)name withExtension:(NSString *)extension;
- (nullable NSURL *)URLForResource:(NSString *)name
            withExtension:(NSString *)extension
             subdirectory:(NSString *)subpath;

- (NSString *)localizedStringForKey:(NSString *)key
                              value:(NSString *)value
                              table:(nullable NSString *)tableName;
- (nullable NSString *)pathForResource:(NSString *)name
                       ofType:(NSString *)extension
                  inDirectory:(NSString *)subpath;
- (nullable NSString *)pathForResource:(NSString *)name ofType:(NSString *)extension inDirectory:(NSString *)subpath forLocalization:(NSString *)localizationName;
- (NSArray *)pathsForResourcesOfType:(NSString *)extension
                         inDirectory:(NSString *)subpath;
- (nullable NSArray *)URLsForResourcesWithExtension:(nullable NSString *)extension subdirectory:(nullable NSString *)subpath;
- (BOOL)load;
- (BOOL)loadAndReturnError:(NSError * _Nullable * _Nullable)error;
- (BOOL)isLoaded;
- (Class)principalClass;


- (Class)classNamed:(NSString *)className;

@end

/* The lookup macros. Localisation tables are not read yet, so these resolve to
 * the key itself - correct for an unlocalised build, and the call sites stay
 * source compatible for when tables land. */
#define NSLocalizedString(key, comment) \
    [[NSBundle mainBundle] localizedStringForKey:(key) value:@"" table:nil]

#define NSLocalizedStringFromTable(key, tbl, comment) \
    [[NSBundle mainBundle] localizedStringForKey:(key) value:@"" table:(tbl)]

#define NSLocalizedStringFromTableInBundle(key, tbl, bundle, comment) \
    [(bundle) localizedStringForKey:(key) value:@"" table:(tbl)]

#define NSLocalizedStringWithDefaultValue(key, tbl, bundle, val, comment) \
    [(bundle) localizedStringForKey:(key) value:(val) table:(tbl)]


NS_ASSUME_NONNULL_END

#endif /* NSBundle_h */
