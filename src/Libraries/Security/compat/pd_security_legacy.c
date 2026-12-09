/*
 * pd_security_legacy.c - the file-based keychain, ACL, privileged execution and code signer calls, with no
 * keychain daemon or signing engine: keychains are not available, signing and privileged launches are not supported.
 * Also the certificate chain of an evaluated trust, from SecTrust's own accessors.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include "../apple/OSX/libsecurity_codesigning/lib/CSCommon.h"
#include <stdio.h>
#include <stdlib.h>

const CFStringRef kSecCodeSignerEntitlements = CFSTR("entitlements");
const CFStringRef kSecCodeSignerFlags = CFSTR("flags");
const CFStringRef kSecCodeSignerIdentity = CFSTR("signer");

OSStatus AuthorizationExecuteWithPrivileges(AuthorizationRef authorization, const char *pathToTool, AuthorizationFlags options,
                                            char *const *arguments, FILE **communicationsPipe)
{
    return errAuthorizationDenied;
}











OSStatus SecCodeSignerCreate(CFDictionaryRef parameters, SecCSFlags flags, void **signer)
{
    if (signer)
        *signer = NULL;
    return errSecCSUnimplemented;
}

OSStatus SecCodeSignerAddSignatureWithErrors(void *signer, SecStaticCodeRef code, SecCSFlags flags, CFErrorRef *errors)
{
    return errSecCSUnimplemented;
}

CFArrayRef SecTrustCopyCertificateChain(SecTrustRef trust)
{
    CFIndex count = trust ? SecTrustGetCertificateCount(trust) : 0;
    if (count <= 0)
        return NULL;
    CFMutableArrayRef chain = CFArrayCreateMutable(NULL, count, &kCFTypeArrayCallBacks);
    for (CFIndex i = 0; i < count; i++) {
        SecCertificateRef c = SecTrustGetCertificateAtIndex(trust, i);
        if (c)
            CFArrayAppendValue(chain, c);
    }
    return chain;
}
