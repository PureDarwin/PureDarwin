/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/* NSLocale is the class CF stamps on its CFLocale instances, so the two are
 * toll-free. The data comes from CFLocale and through it from ICU. */

#import <Foundation/NSLocale.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSCharacterSet.h>
#import <Foundation/NSCoder.h>
#include <CoreFoundation/CFLocale.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <dispatch/dispatch.h>

// CFAutorelease crashes on NULL, which CF answers for a missing value
static CFTypeRef _ar(CFTypeRef object) {
    return object != NULL ? CFAutorelease(object) : NULL;
}

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);

// the strings are CF's own key values
NSLocaleKey const NSLocaleIdentifier = @"kCFLocaleIdentifierKey";
NSLocaleKey const NSLocaleLanguageCode = @"kCFLocaleLanguageCodeKey";
NSLocaleKey const NSLocaleCountryCode = @"kCFLocaleCountryCodeKey";
NSLocaleKey const NSLocaleScriptCode = @"kCFLocaleScriptCodeKey";
NSLocaleKey const NSLocaleVariantCode = @"kCFLocaleVariantCodeKey";
NSLocaleKey const NSLocaleExemplarCharacterSet = @"kCFLocaleExemplarCharacterSetKey";
NSLocaleKey const NSLocaleCalendar = @"kCFLocaleCalendarKey";
NSLocaleKey const NSLocaleCollationIdentifier = @"collation";
NSLocaleKey const NSLocaleUsesMetricSystem = @"kCFLocaleUsesMetricSystemKey";
NSLocaleKey const NSLocaleMeasurementSystem = @"kCFLocaleMeasurementSystemKey";
NSLocaleKey const NSLocaleDecimalSeparator = @"kCFLocaleDecimalSeparatorKey";
NSLocaleKey const NSLocaleGroupingSeparator = @"kCFLocaleGroupingSeparatorKey";
NSLocaleKey const NSLocaleCurrencySymbol = @"kCFLocaleCurrencySymbolKey";
NSLocaleKey const NSLocaleCurrencyCode = @"currency";
NSLocaleKey const NSLocaleCollatorIdentifier = @"kCFLocaleCollatorIdentifierKey";
NSLocaleKey const NSLocaleQuotationBeginDelimiterKey = @"kCFLocaleQuotationBeginDelimiterKey";
NSLocaleKey const NSLocaleQuotationEndDelimiterKey = @"kCFLocaleQuotationEndDelimiterKey";
NSLocaleKey const NSLocaleAlternateQuotationBeginDelimiterKey = @"kCFLocaleAlternateQuotationBeginDelimiterKey";
NSLocaleKey const NSLocaleAlternateQuotationEndDelimiterKey = @"kCFLocaleAlternateQuotationEndDelimiterKey";

// the browser links CoreFoundation statically, and CFLocale.c already defines this
#ifndef __EMSCRIPTEN__
NSString *const NSCurrentLocaleDidChangeNotification = @"kCFLocaleCurrentLocaleDidChangeNotification";
#endif

/* What +alloc hands back for NSLocale itself, the init methods return CF's instance instead. */
@interface __NSPlaceholderLocale : NSLocale
@end

@implementation __NSPlaceholderLocale
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }
@end

/* +autoupdatingCurrentLocale: forwards to the current locale at the time of each call. */
@interface __NSAutoLocale : NSLocale
@end

static CFLocaleRef _cfLocale(NSLocale *locale) {
    if (_CFIsObjC(CFLocaleGetTypeID(), (void *)locale)) {
        return (CFLocaleRef)_ar(CFLocaleCopyCurrent());
    }
    return (CFLocaleRef)locale;
}

#define CFL _cfLocale(self)

static NSString *_stringValue(NSLocale *locale, CFLocaleKey key) {
    CFTypeRef value = CFLocaleGetValue(_cfLocale(locale), key);

    return (value != NULL && CFGetTypeID(value) == CFStringGetTypeID()) ? (NSString *)value : nil;
}

@implementation NSLocale

+ (instancetype)allocWithZone:(NSZone *)zone {
    static __NSPlaceholderLocale *placeholder;
    static dispatch_once_t once;

    if (self != [NSLocale class]) {
        return [super allocWithZone:zone];
    }
    dispatch_once(&once, ^{
        placeholder = NSAllocateObject([__NSPlaceholderLocale class], 0, NULL);
    });
    return (id)placeholder;
}

+ (NSLocale *)currentLocale {
    return (NSLocale *)_ar(CFLocaleCopyCurrent());
}

+ (NSLocale *)autoupdatingCurrentLocale {
    static __NSAutoLocale *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        shared = NSAllocateObject([__NSAutoLocale class], 0, NULL);
    });
    return (NSLocale *)shared;
}

+ (NSLocale *)systemLocale {
    return (NSLocale *)CFLocaleGetSystem();
}

+ (instancetype)localeWithLocaleIdentifier:(NSString *)identifier {
    return [[[self alloc] initWithLocaleIdentifier:identifier] autorelease];
}

+ (NSArray *)preferredLanguages {
    return (NSArray *)_ar(CFLocaleCopyPreferredLanguages());
}

// the code lists come from CF, which reads them from ICU
+ (NSArray *)availableLocaleIdentifiers {
    return (NSArray *)_ar(CFLocaleCopyAvailableLocaleIdentifiers());
}

+ (NSArray *)ISOLanguageCodes {
    return (NSArray *)_ar(CFLocaleCopyISOLanguageCodes());
}

+ (NSArray *)ISOCountryCodes {
    return (NSArray *)_ar(CFLocaleCopyISOCountryCodes());
}

+ (NSArray *)ISOCurrencyCodes {
    return (NSArray *)_ar(CFLocaleCopyISOCurrencyCodes());
}

+ (NSArray *)commonISOCurrencyCodes {
    return (NSArray *)_ar(CFLocaleCopyCommonISOCurrencyCodes());
}

+ (NSString *)canonicalLocaleIdentifierFromString:(NSString *)string {
    if (string == nil) {
        return nil;
    }
    // CF keeps a hyphen as it finds it, the identifier form has underscores
    string = [string stringByReplacingOccurrencesOfString:@"-" withString:@"_"];
    return (NSString *)_ar(CFLocaleCreateCanonicalLocaleIdentifierFromString(kCFAllocatorDefault, (CFStringRef)string));
}

+ (NSString *)canonicalLanguageIdentifierFromString:(NSString *)string {
    if (string == nil) {
        return nil;
    }
    return (NSString *)_ar(CFLocaleCreateCanonicalLanguageIdentifierFromString(kCFAllocatorDefault, (CFStringRef)string));
}

+ (NSDictionary *)componentsFromLocaleIdentifier:(NSString *)identifier {
    if (identifier == nil) {
        return nil;
    }
    return (NSDictionary *)_ar(CFLocaleCreateComponentsFromLocaleIdentifier(kCFAllocatorDefault, (CFStringRef)identifier));
}

+ (NSString *)localeIdentifierFromComponents:(NSDictionary *)dict {
    if (dict == nil) {
        return nil;
    }
    return (NSString *)_ar(CFLocaleCreateLocaleIdentifierFromComponents(kCFAllocatorDefault, (CFDictionaryRef)dict));
}

+ (NSLocaleLanguageDirection)characterDirectionForLanguage:(NSString *)isoLangCode {
    return (NSLocaleLanguageDirection)CFLocaleGetLanguageCharacterDirection((CFStringRef)isoLangCode);
}

+ (NSLocaleLanguageDirection)lineDirectionForLanguage:(NSString *)isoLangCode {
    return (NSLocaleLanguageDirection)CFLocaleGetLanguageLineDirection((CFStringRef)isoLangCode);
}

- (instancetype)initWithLocaleIdentifier:(NSString *)identifier {
    return (id)CFLocaleCreate(kCFAllocatorDefault, (CFStringRef)identifier);
}

- (NSString *)localeIdentifier {
    return (NSString *)CFLocaleGetIdentifier(CFL);
}

- (id)objectForKey:(NSLocaleKey)key {
    return (id)CFLocaleGetValue(CFL, (CFStringRef)key);
}

- (NSString *)displayNameForKey:(NSLocaleKey)key value:(id)value {
    CFStringRef name = CFLocaleCopyDisplayNameForPropertyValue(CFL, (CFStringRef)key, (CFStringRef)value);

    return (name != NULL) ? (id)_ar(name) : nil;
}

// what CF sends for a locale it did not make
- (NSString *)_copyDisplayNameForKey:(NSLocaleKey)key value:(id)value {
    return [[self displayNameForKey:key value:value] retain];
}

- (NSString *)localizedStringForLocaleIdentifier:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleIdentifier value:code] : nil;
}

- (NSString *)localizedStringForLanguageCode:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleLanguageCode value:code] : nil;
}

- (NSString *)localizedStringForCountryCode:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleCountryCode value:code] : nil;
}

- (NSString *)localizedStringForScriptCode:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleScriptCode value:code] : nil;
}

- (NSString *)localizedStringForVariantCode:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleVariantCode value:code] : nil;
}

- (NSString *)localizedStringForCollationIdentifier:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleCollationIdentifier value:code] : nil;
}

- (NSString *)localizedStringForCollatorIdentifier:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleCollatorIdentifier value:code] : nil;
}

- (NSString *)localizedStringForCurrencyCode:(NSString *)code {
    return code != nil ? [self displayNameForKey:NSLocaleCurrencyCode value:code] : nil;
}

- (NSString *)localizedStringForCalendarIdentifier:(NSString *)code {
    return code != nil ? [self displayNameForKey:(NSLocaleKey)kCFLocaleCalendarIdentifier value:code] : nil;
}

- (NSString *)languageCode { return _stringValue(self, kCFLocaleLanguageCode); }
- (NSString *)countryCode { return _stringValue(self, kCFLocaleCountryCode); }
- (NSString *)scriptCode { return _stringValue(self, kCFLocaleScriptCode); }
- (NSString *)variantCode { return _stringValue(self, kCFLocaleVariantCode); }
- (NSCharacterSet *)exemplarCharacterSet { return (NSCharacterSet *)CFLocaleGetValue(CFL, kCFLocaleExemplarCharacterSet); }
- (NSString *)collationIdentifier { return _stringValue(self, kCFLocaleCollationIdentifier); }
- (NSString *)decimalSeparator { return _stringValue(self, kCFLocaleDecimalSeparator); }
- (NSString *)groupingSeparator { return _stringValue(self, kCFLocaleGroupingSeparator); }
- (NSString *)currencySymbol { return _stringValue(self, kCFLocaleCurrencySymbol); }
- (NSString *)currencyCode { return _stringValue(self, kCFLocaleCurrencyCode); }
- (NSString *)collatorIdentifier { return _stringValue(self, kCFLocaleCollatorIdentifier); }
- (NSString *)quotationBeginDelimiter { return _stringValue(self, kCFLocaleQuotationBeginDelimiterKey); }
- (NSString *)quotationEndDelimiter { return _stringValue(self, kCFLocaleQuotationEndDelimiterKey); }
- (NSString *)alternateQuotationBeginDelimiter { return _stringValue(self, kCFLocaleAlternateQuotationBeginDelimiterKey); }
- (NSString *)alternateQuotationEndDelimiter { return _stringValue(self, kCFLocaleAlternateQuotationEndDelimiterKey); }

- (BOOL)usesMetricSystem {
    CFTypeRef value = CFLocaleGetValue(CFL, kCFLocaleUsesMetricSystem);

    return value == kCFBooleanTrue;
}

- (BOOL)isEqual:(id)other {
    if (other == self) {
        return YES;
    }
    if (![other isKindOfClass:[NSLocale class]] || _CFIsObjC(CFLocaleGetTypeID(), (void *)self)
        || _CFIsObjC(CFLocaleGetTypeID(), (void *)other)) {
        return NO;
    }
    return CFEqual((CFTypeRef)self, (CFTypeRef)other) ? YES : NO;
}

- (NSUInteger)hash {
    return _CFIsObjC(CFLocaleGetTypeID(), (void *)self) ? (NSUInteger)(uintptr_t)self : (NSUInteger)CFHash((CFTypeRef)self);
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%@ (%@)", [self localeIdentifier], [self class] == [__NSAutoLocale class] ? @"autoupdatingCurrent" : @"current"];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

- (void)encodeWithCoder:(NSCoder *)coder {
    if ([coder allowsKeyedCoding]) {
        [coder encodeObject:[self localeIdentifier] forKey:@"NS.identifier"];
    }
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    NSString *identifier = [coder decodeObjectForKey:@"NS.identifier"];

    return [self initWithLocaleIdentifier:identifier != nil ? identifier : @""];
}

// CF owns the count of the objects CF made, NSObject's would let CFRelease free them under a retainer
- (id)retain {
    if (_CFIsObjC(CFLocaleGetTypeID(), (void *)self)) {
        return [super retain];
    }
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (_CFIsObjC(CFLocaleGetTypeID(), (void *)self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (_CFIsObjC(CFLocaleGetTypeID(), (void *)self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (_CFIsObjC(CFLocaleGetTypeID(), (void *)self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (_CFIsObjC(CFLocaleGetTypeID(), (void *)self)) {
        return [super retainCount];
    }
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

@end

@implementation __NSAutoLocale

- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }

// only equal to itself, whatever the current locale is
- (BOOL)isEqual:(id)other {
    return other == self;
}

- (NSUInteger)hash {
    return (NSUInteger)(uintptr_t)self;
}

// an archive of it holds no fields and decodes to the auto-updating locale again
- (void)encodeWithCoder:(NSCoder *)coder {
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    return (id)[NSLocale autoupdatingCurrentLocale];
}

@end

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSCFLocaleBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFLocaleGetTypeID(), "NSLocale");
}
#endif
