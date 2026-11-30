// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>
#include <Security/SecBase.h>
#include <Security/SecCertificate.h>
#include <Security/SecIdentity.h>
#include <Security/SecItem.h>

OSStatus SecIdentityCreateWithCertificate(CFTypeRef keychainOrArray, SecCertificateRef certificate,
                                          SecIdentityRef *identity)
{
    if (identity == NULL)
        return errSecParam;
    *identity = NULL;
    if (certificate == NULL || CFGetTypeID(certificate) != SecCertificateGetTypeID())
        return errSecParam;
    // The current SecItem backend cannot restrict queries to legacy keychains.
    if (keychainOrArray != NULL)
        return errSecUnimplemented;

    const void *keys[] = { kSecClass, kSecReturnRef, kSecMatchLimit };
    const void *values[] = { kSecClassIdentity, kCFBooleanTrue, kSecMatchLimitAll };
    CFDictionaryRef query = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 3,
                                               &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (query == NULL)
        return errSecAllocate;

    CFTypeRef matches = NULL;
    OSStatus status = SecItemCopyMatching(query, &matches);
    CFRelease(query);
    if (status != errSecSuccess) {
        if (matches != NULL)
            CFRelease(matches);
        return status;
    }
    if (matches == NULL)
        return errSecItemNotFound;

    const Boolean isArray = CFGetTypeID(matches) == CFArrayGetTypeID();
    const CFIndex count = isArray ? CFArrayGetCount((CFArrayRef)matches) : 1;
    for (CFIndex i = 0; i < count; i++) {
        CFTypeRef entry = isArray ? CFArrayGetValueAtIndex((CFArrayRef)matches, i) : matches;
        if (CFGetTypeID(entry) != SecIdentityGetTypeID())
            continue;
        SecCertificateRef candidate = NULL;
        if (SecIdentityCopyCertificate((SecIdentityRef)entry, &candidate) != errSecSuccess)
            continue;
        const Boolean matchesCertificate = CFEqual(certificate, candidate);
        CFRelease(candidate);
        if (matchesCertificate) {
            *identity = (SecIdentityRef)CFRetain(entry);
            break;
        }
    }
    CFRelease(matches);
    return *identity != NULL ? errSecSuccess : errSecItemNotFound;
}
