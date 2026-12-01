// pd_legacy_keychain.c - the macOS SecKeychain password calls, kept in secd's item store
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// macOS keeps these items in the file-based login keychain behind securityd and CSSM. Here they
// are ordinary SecItem items in one access group every client of a user shares, as every app can
// reach the login keychain. There are no per-item ACLs, so no app is ever prompted or refused.
// Item and keychain references are CF dictionaries and a CF string, released with CFRelease.

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <stdlib.h>
#include <string.h>


#define PD_FOURCC(a, b, c, d) (((UInt32)(a) << 24) | ((UInt32)(b) << 16) | ((UInt32)(c) << 8) | (UInt32)(d))
#define kSecInternetPasswordItemClass PD_FOURCC('i', 'n', 'e', 't')
#define kSecGenericPasswordItemClass PD_FOURCC('g', 'e', 'n', 'p')
#define kSecUnlockStateStatus 1
#define kSecReadPermStatus 2
#define kSecWritePermStatus 4

#define PD_SHARED_ACCESS_GROUP CFSTR("com.apple.puredarwin.shared")

enum { ATTR_STRING, ATTR_NUMBER, ATTR_FOURCC, ATTR_DATA };
static const struct {
    UInt32 tag;
    const CFStringRef *key;
    int kind;
} attr_map[] = {
    { PD_FOURCC('s', 'v', 'c', 'e'), &kSecAttrService, ATTR_STRING },
    { PD_FOURCC('a', 'c', 'c', 't'), &kSecAttrAccount, ATTR_STRING },
    { PD_FOURCC('l', 'a', 'b', 'l'), &kSecAttrLabel, ATTR_STRING },
    { PD_FOURCC('d', 'e', 's', 'c'), &kSecAttrDescription, ATTR_STRING },
    { PD_FOURCC('i', 'c', 'm', 't'), &kSecAttrComment, ATTR_STRING },
    { PD_FOURCC('s', 'r', 'v', 'r'), &kSecAttrServer, ATTR_STRING },
    { PD_FOURCC('s', 'd', 'm', 'n'), &kSecAttrSecurityDomain, ATTR_STRING },
    { PD_FOURCC('p', 'a', 't', 'h'), &kSecAttrPath, ATTR_STRING },
    { PD_FOURCC('c', 'r', 't', 'r'), &kSecAttrCreator, ATTR_NUMBER },
    { PD_FOURCC('t', 'y', 'p', 'e'), &kSecAttrType, ATTR_NUMBER },
    { PD_FOURCC('p', 'o', 'r', 't'), &kSecAttrPort, ATTR_NUMBER },
    { PD_FOURCC('p', 't', 'c', 'l'), &kSecAttrProtocol, ATTR_FOURCC },
    { PD_FOURCC('a', 't', 'y', 'p'), &kSecAttrAuthenticationType, ATTR_FOURCC },
    { PD_FOURCC('g', 'e', 'n', 'a'), &kSecAttrGeneric, ATTR_DATA },
};

static CFStringRef class_value(SecItemClass cls)
{
    if (cls == kSecInternetPasswordItemClass)
        return kSecClassInternetPassword;
    if (cls == kSecGenericPasswordItemClass)
        return kSecClassGenericPassword;
    return NULL;
}

static CFMutableDictionaryRef new_query(CFStringRef cls)
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(q, kSecClass, cls);
    CFDictionarySetValue(q, kSecAttrAccessGroup, PD_SHARED_ACCESS_GROUP);
    return q;
}

static void set_string(CFMutableDictionaryRef d, CFStringRef key, const void *bytes, UInt32 len)
{
    if (!bytes)
        return;
    CFStringRef s = CFStringCreateWithBytes(NULL, bytes, len, kCFStringEncodingUTF8, false);
    if (s) {
        CFDictionarySetValue(d, key, s);
        CFRelease(s);
    }
}

static void set_number(CFMutableDictionaryRef d, CFStringRef key, SInt32 v)
{
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &v);
    CFDictionarySetValue(d, key, n);
    CFRelease(n);
}

static void set_fourcc(CFMutableDictionaryRef d, CFStringRef key, UInt32 v)
{
    char s[4] = { (char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v };
    set_string(d, key, s, 4);
}

static void apply_attributes(CFMutableDictionaryRef d, const SecKeychainAttributeList *list)
{
    if (!list)
        return;
    for (UInt32 i = 0; i < list->count; i++) {
        const SecKeychainAttribute *a = &list->attr[i];
        for (size_t m = 0; m < sizeof(attr_map) / sizeof(attr_map[0]); m++) {
            if (attr_map[m].tag != a->tag)
                continue;
            UInt32 v = 0;
            switch (attr_map[m].kind) {
            case ATTR_STRING:
                set_string(d, *attr_map[m].key, a->data, a->length);
                break;
            case ATTR_NUMBER:
            case ATTR_FOURCC:
                if (a->data && a->length == 4) {
                    memcpy(&v, a->data, 4);
                    if (attr_map[m].kind == ATTR_NUMBER)
                        set_number(d, *attr_map[m].key, (SInt32)v);
                    else
                        set_fourcc(d, *attr_map[m].key, v);
                } else if (a->data && a->length == 2 && attr_map[m].kind == ATTR_NUMBER) {
                    UInt16 s;
                    memcpy(&s, a->data, 2);
                    set_number(d, *attr_map[m].key, s);
                }
                break;
            case ATTR_DATA: {
                CFDataRef data = CFDataCreate(NULL, a->data, a->length);
                CFDictionarySetValue(d, *attr_map[m].key, data);
                CFRelease(data);
                break;
            }
            }
        }
    }
}

static SecKeychainItemRef make_item_ref(CFStringRef cls, CFDataRef pref)
{
    const void *keys[] = { kSecClass, kSecValuePersistentRef };
    const void *values[] = { cls, pref };
    return (SecKeychainItemRef)CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static OSStatus copy_data_out(CFDataRef data, UInt32 *length, void **out)
{
    if (length)
        *length = data ? (UInt32)CFDataGetLength(data) : 0;
    if (out) {
        size_t n = data ? (size_t)CFDataGetLength(data) : 0;
        *out = malloc(n ? n : 1);
        if (!*out)
            return errSecAllocate;
        if (n)
            memcpy(*out, CFDataGetBytePtr(data), n);
    }
    return errSecSuccess;
}

// adds an item and hands back a reference to it
static OSStatus add_item(CFMutableDictionaryRef attrs, UInt32 length, const void *data, SecKeychainItemRef *itemRef)
{
    if (data) {
        CFDataRef d = CFDataCreate(NULL, data, length);
        CFDictionarySetValue(attrs, kSecValueData, d);
        CFRelease(d);
    }
    if (itemRef)
        CFDictionarySetValue(attrs, kSecReturnPersistentRef, kCFBooleanTrue);
    CFTypeRef result = NULL;
    OSStatus status = SecItemAdd(attrs, itemRef ? &result : NULL);
    if (itemRef) {
        *itemRef = NULL;
        if (status == errSecSuccess && result && CFGetTypeID(result) == CFDataGetTypeID())
            *itemRef = make_item_ref(CFDictionaryGetValue(attrs, kSecClass), result);
    }
    if (result)
        CFRelease(result);
    return status;
}

// finds the first match, its data and a reference to it
static OSStatus find_item(CFMutableDictionaryRef q, UInt32 *length, void **data, SecKeychainItemRef *itemRef)
{
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFDictionarySetValue(q, kSecReturnAttributes, kCFBooleanTrue);
    if (itemRef)
        CFDictionarySetValue(q, kSecReturnPersistentRef, kCFBooleanTrue);
    if (data || length)
        CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFTypeRef result = NULL;
    OSStatus status = SecItemCopyMatching(q, &result);
    if (status == errSecSuccess && (!result || CFGetTypeID(result) != CFDictionaryGetTypeID()))
        status = errSecItemNotFound;
    if (status == errSecSuccess) {
        if (data || length)
            status = copy_data_out(CFDictionaryGetValue(result, kSecValueData), length, data);
        if (status == errSecSuccess && itemRef)
            *itemRef = make_item_ref(CFDictionaryGetValue(q, kSecClass), CFDictionaryGetValue(result, kSecValuePersistentRef));
    }
    if (result)
        CFRelease(result);
    return status;
}

OSStatus SecKeychainAddGenericPassword(SecKeychainRef keychain, UInt32 serviceNameLength, const char *serviceName,
                                       UInt32 accountNameLength, const char *accountName, UInt32 passwordLength,
                                       const void *passwordData, SecKeychainItemRef *itemRef)
{
    (void)keychain;
    CFMutableDictionaryRef q = new_query(kSecClassGenericPassword);
    set_string(q, kSecAttrService, serviceName, serviceNameLength);
    set_string(q, kSecAttrAccount, accountName, accountNameLength);
    // the login keychain labels a password with its service
    set_string(q, kSecAttrLabel, serviceName, serviceNameLength);
    OSStatus status = add_item(q, passwordLength, passwordData ? passwordData : "", itemRef);
    CFRelease(q);
    return status;
}

OSStatus SecKeychainFindGenericPassword(CFTypeRef keychainOrArray, UInt32 serviceNameLength, const char *serviceName,
                                        UInt32 accountNameLength, const char *accountName, UInt32 *passwordLength,
                                        void **passwordData, SecKeychainItemRef *itemRef)
{
    (void)keychainOrArray;
    if (passwordData)
        *passwordData = NULL;
    if (itemRef)
        *itemRef = NULL;
    CFMutableDictionaryRef q = new_query(kSecClassGenericPassword);
    set_string(q, kSecAttrService, serviceName, serviceNameLength);
    set_string(q, kSecAttrAccount, accountName, accountNameLength);
    OSStatus status = find_item(q, passwordLength, passwordData, itemRef);
    CFRelease(q);
    return status;
}

static void set_internet(CFMutableDictionaryRef q, UInt32 serverNameLength, const char *serverName,
                         UInt32 securityDomainLength, const char *securityDomain, UInt32 accountNameLength,
                         const char *accountName, UInt32 pathLength, const char *path, UInt16 port,
                         FourCharCode protocol, FourCharCode authenticationType)
{
    set_string(q, kSecAttrServer, serverName, serverNameLength);
    set_string(q, kSecAttrSecurityDomain, securityDomain, securityDomainLength);
    set_string(q, kSecAttrAccount, accountName, accountNameLength);
    set_string(q, kSecAttrPath, path, pathLength);
    if (port)
        set_number(q, kSecAttrPort, port);
    if (protocol)
        set_fourcc(q, kSecAttrProtocol, protocol);
    // 0 and kSecAuthenticationTypeAny ('any ') leave the type open
    if (authenticationType && authenticationType != PD_FOURCC('a', 'n', 'y', ' '))
        set_fourcc(q, kSecAttrAuthenticationType, authenticationType);
}

OSStatus SecKeychainAddInternetPassword(SecKeychainRef keychain, UInt32 serverNameLength, const char *serverName,
                                        UInt32 securityDomainLength, const char *securityDomain,
                                        UInt32 accountNameLength, const char *accountName, UInt32 pathLength,
                                        const char *path, UInt16 port, FourCharCode protocol,
                                        FourCharCode authenticationType, UInt32 passwordLength,
                                        const void *passwordData, SecKeychainItemRef *itemRef)
{
    (void)keychain;
    CFMutableDictionaryRef q = new_query(kSecClassInternetPassword);
    set_internet(q, serverNameLength, serverName, securityDomainLength, securityDomain, accountNameLength,
                 accountName, pathLength, path, port, protocol, authenticationType);
    set_string(q, kSecAttrLabel, serverName, serverNameLength);
    OSStatus status = add_item(q, passwordLength, passwordData ? passwordData : "", itemRef);
    CFRelease(q);
    return status;
}

OSStatus SecKeychainFindInternetPassword(CFTypeRef keychainOrArray, UInt32 serverNameLength, const char *serverName,
                                         UInt32 securityDomainLength, const char *securityDomain,
                                         UInt32 accountNameLength, const char *accountName, UInt32 pathLength,
                                         const char *path, UInt16 port, FourCharCode protocol,
                                         FourCharCode authenticationType, UInt32 *passwordLength,
                                         void **passwordData, SecKeychainItemRef *itemRef)
{
    (void)keychainOrArray;
    if (passwordData)
        *passwordData = NULL;
    if (itemRef)
        *itemRef = NULL;
    CFMutableDictionaryRef q = new_query(kSecClassInternetPassword);
    set_internet(q, serverNameLength, serverName, securityDomainLength, securityDomain, accountNameLength,
                 accountName, pathLength, path, port, protocol, authenticationType);
    OSStatus status = find_item(q, passwordLength, passwordData, itemRef);
    CFRelease(q);
    return status;
}

OSStatus SecKeychainItemCreateFromContent(SecItemClass itemClass, SecKeychainAttributeList *attrList, UInt32 length,
                                          const void *data, SecKeychainRef keychainRef, SecAccessRef initialAccess,
                                          SecKeychainItemRef *itemRef)
{
    (void)keychainRef;
    (void)initialAccess;
    CFStringRef cls = class_value(itemClass);
    if (!cls)
        return errSecUnimplemented;
    CFMutableDictionaryRef q = new_query(cls);
    apply_attributes(q, attrList);
    OSStatus status = add_item(q, length, data, itemRef);
    CFRelease(q);
    return status;
}

static bool is_item_ref(SecKeychainItemRef item)
{
    return item && CFGetTypeID((CFTypeRef)item) == CFDictionaryGetTypeID() &&
           CFDictionaryGetValue((CFDictionaryRef)item, kSecValuePersistentRef);
}

static CFMutableDictionaryRef item_query(SecKeychainItemRef item)
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(q, kSecValuePersistentRef, CFDictionaryGetValue((CFDictionaryRef)item, kSecValuePersistentRef));
    return q;
}

OSStatus SecKeychainItemDelete(SecKeychainItemRef itemRef)
{
    if (!is_item_ref(itemRef))
        return errSecInvalidItemRef;
    CFMutableDictionaryRef q = item_query(itemRef);
    OSStatus status = SecItemDelete(q);
    CFRelease(q);
    return status;
}

OSStatus SecKeychainItemModifyAttributesAndData(SecKeychainItemRef itemRef, const SecKeychainAttributeList *attrList,
                                                UInt32 length, const void *data)
{
    if (!is_item_ref(itemRef))
        return errSecInvalidItemRef;
    CFMutableDictionaryRef update = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    apply_attributes(update, attrList);
    if (data) {
        CFDataRef d = CFDataCreate(NULL, data, length);
        CFDictionarySetValue(update, kSecValueData, d);
        CFRelease(d);
    }
    OSStatus status = errSecSuccess;
    if (CFDictionaryGetCount(update)) {
        CFMutableDictionaryRef q = item_query(itemRef);
        status = SecItemUpdate(q, update);
        CFRelease(q);
    }
    CFRelease(update);
    return status;
}

OSStatus SecKeychainItemModifyContent(SecKeychainItemRef itemRef, const SecKeychainAttributeList *attrList,
                                      UInt32 length, const void *data)
{
    return SecKeychainItemModifyAttributesAndData(itemRef, attrList, length, data);
}

// fills the attributes asked for, and the data when outData is given
static OSStatus copy_content(SecKeychainItemRef itemRef, SecItemClass *itemClass, SecKeychainAttributeList *attrList,
                             UInt32 *length, void **outData)
{
    if (!is_item_ref(itemRef))
        return errSecInvalidItemRef;
    CFMutableDictionaryRef q = item_query(itemRef);
    CFDictionarySetValue(q, kSecReturnAttributes, kCFBooleanTrue);
    if (outData || length)
        CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFTypeRef result = NULL;
    OSStatus status = SecItemCopyMatching(q, &result);
    CFRelease(q);
    if (status == errSecSuccess && (!result || CFGetTypeID(result) != CFDictionaryGetTypeID()))
        status = errSecItemNotFound;
    if (status == errSecSuccess && itemClass) {
        CFTypeRef cls = CFDictionaryGetValue((CFDictionaryRef)itemRef, kSecClass);
        *itemClass = cls && CFEqual(cls, kSecClassInternetPassword) ? kSecInternetPasswordItemClass : kSecGenericPasswordItemClass;
    }
    if (status == errSecSuccess && attrList) {
        for (UInt32 i = 0; i < attrList->count; i++) {
            SecKeychainAttribute *a = &attrList->attr[i];
            a->length = 0;
            a->data = NULL;
            for (size_t m = 0; m < sizeof(attr_map) / sizeof(attr_map[0]); m++) {
                if (attr_map[m].tag != a->tag)
                    continue;
                CFTypeRef v = CFDictionaryGetValue(result, *attr_map[m].key);
                if (!v)
                    break;
                if (CFGetTypeID(v) == CFStringGetTypeID()) {
                    CFIndex max = CFStringGetMaximumSizeForEncoding(CFStringGetLength(v), kCFStringEncodingUTF8) + 1;
                    char *s = malloc((size_t)max);
                    if (s && CFStringGetCString(v, s, max, kCFStringEncodingUTF8)) {
                        a->data = s;
                        a->length = (UInt32)strlen(s);
                    } else {
                        free(s);
                    }
                } else if (CFGetTypeID(v) == CFNumberGetTypeID()) {
                    UInt32 *n = malloc(4);
                    if (n) {
                        CFNumberGetValue(v, kCFNumberSInt32Type, n);
                        a->data = n;
                        a->length = 4;
                    }
                } else if (CFGetTypeID(v) == CFDataGetTypeID()) {
                    copy_data_out(v, &a->length, &a->data);
                }
                break;
            }
        }
    }
    if (status == errSecSuccess && (outData || length))
        status = copy_data_out(CFDictionaryGetValue(result, kSecValueData), length, outData);
    if (result)
        CFRelease(result);
    return status;
}

OSStatus SecKeychainItemCopyContent(SecKeychainItemRef itemRef, SecItemClass *itemClass,
                                    SecKeychainAttributeList *attrList, UInt32 *length, void **outData)
{
    return copy_content(itemRef, itemClass, attrList, length, outData);
}

OSStatus SecKeychainItemFreeContent(SecKeychainAttributeList *attrList, void *data)
{
    if (attrList) {
        for (UInt32 i = 0; i < attrList->count; i++) {
            free(attrList->attr[i].data);
            attrList->attr[i].data = NULL;
        }
    }
    free(data);
    return errSecSuccess;
}

OSStatus SecKeychainItemCopyAttributesAndData(SecKeychainItemRef itemRef, SecKeychainAttributeInfo *info,
                                              SecItemClass *itemClass, SecKeychainAttributeList **attrList,
                                              UInt32 *length, void **outData)
{
    if (attrList) {
        *attrList = NULL;
        if (info && info->count) {
            SecKeychainAttributeList *list = calloc(1, sizeof(*list));
            SecKeychainAttribute *attrs = calloc(info->count, sizeof(*attrs));
            if (!list || !attrs) {
                free(list);
                free(attrs);
                return errSecAllocate;
            }
            for (UInt32 i = 0; i < info->count; i++)
                attrs[i].tag = info->tag[i];
            list->count = info->count;
            list->attr = attrs;
            *attrList = list;
        }
    }
    OSStatus status = copy_content(itemRef, itemClass, attrList ? *attrList : NULL, length, outData);
    if (status != errSecSuccess && attrList && *attrList) {
        SecKeychainItemFreeContent(*attrList, NULL);
        free((*attrList)->attr);
        free(*attrList);
        *attrList = NULL;
    }
    return status;
}

OSStatus SecKeychainItemFreeAttributesAndData(SecKeychainAttributeList *attrList, void *data)
{
    SecKeychainItemFreeContent(attrList, data);
    if (attrList) {
        free(attrList->attr);
        free(attrList);
    }
    return errSecSuccess;
}

// one keychain, the login keychain, which every call above uses whatever keychain it names
static SecKeychainRef default_keychain(void)
{
    return (SecKeychainRef)CFRetain(CFSTR("login.keychain-db"));
}

OSStatus SecKeychainCopyDefault(SecKeychainRef *keychain)
{
    if (!keychain)
        return errSecParam;
    *keychain = default_keychain();
    return errSecSuccess;
}

// only the login keychain exists: any other file name finds no keychain, as a path with no file behind it does
OSStatus SecKeychainOpen(const char *pathName, SecKeychainRef *keychain)
{
    if (!pathName || !keychain)
        return errSecParam;
    const char *base = strrchr(pathName, '/');
    base = base ? base + 1 : pathName;
    if (strcmp(base, "login.keychain") != 0 && strcmp(base, "login.keychain-db") != 0)
        return errSecNoSuchKeychain;
    *keychain = default_keychain();
    return errSecSuccess;
}

// every preference domain has the one login keychain
OSStatus SecKeychainCopyDomainDefault(SecPreferencesDomain domain, SecKeychainRef *keychain)
{
    (void)domain;
    return SecKeychainCopyDefault(keychain);
}

OSStatus SecKeychainCopyLogin(SecKeychainRef *keychain)
{
    return SecKeychainCopyDefault(keychain);
}

OSStatus SecKeychainItemCopyKeychain(SecKeychainItemRef itemRef, SecKeychainRef *keychainRef)
{
    if (!is_item_ref(itemRef) || !keychainRef)
        return errSecParam;
    *keychainRef = default_keychain();
    return errSecSuccess;
}

OSStatus SecKeychainGetStatus(SecKeychainRef keychain, SecKeychainStatus *keychainStatus)
{
    (void)keychain;
    if (!keychainStatus)
        return errSecParam;
    // never locked, there is no lock to unlock
    *keychainStatus = kSecUnlockStateStatus | kSecReadPermStatus | kSecWritePermStatus;
    return errSecSuccess;
}

// the keychain never locks or changes under an app, so callbacks are taken and never called
OSStatus SecKeychainAddCallback(SecKeychainCallback callbackFunction, SecKeychainEventMask eventMask, void *userContext)
{
    (void)eventMask;
    (void)userContext;
    return callbackFunction ? errSecSuccess : errSecParam;
}

OSStatus SecKeychainRemoveCallback(SecKeychainCallback callbackFunction)
{
    return callbackFunction ? errSecSuccess : errSecParam;
}

// access objects carry no ACLs, nothing enforces them
OSStatus SecAccessCreate(CFStringRef descriptor, CFArrayRef trustedlist, SecAccessRef *accessRef)
{
    (void)descriptor;
    (void)trustedlist;
    if (!accessRef)
        return errSecParam;
    *accessRef = (SecAccessRef)CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return errSecSuccess;
}

OSStatus SecAccessCopyACLList(SecAccessRef accessRef, CFArrayRef *aclList)
{
    if (!accessRef || !aclList)
        return errSecParam;
    *aclList = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return errSecSuccess;
}

// SecAccessCopyACLList hands out no ACLs, so any ACL passed here is not one of ours
OSStatus SecACLCopyContents(SecACLRef acl, CFArrayRef *applicationList, CFStringRef *description, void *promptSelector)
{
    (void)acl;
    (void)applicationList;
    (void)description;
    (void)promptSelector;
    return errSecParam;
}

OSStatus SecACLSetContents(SecACLRef acl, CFArrayRef applicationList, CFStringRef description, UInt16 promptSelector)
{
    (void)acl;
    (void)applicationList;
    (void)description;
    (void)promptSelector;
    return errSecParam;
}
