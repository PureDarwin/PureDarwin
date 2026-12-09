/*
 * pd_security_codesign_misc.c - the keychain-side calls that pd_security_codesign.c answered next to code signing
 *
 * Code signing itself is Apple's engine now (apple-55471/libsecurity_codesigning). These are the preferred
 * identity, trust settings and trusted application calls, which belong to the keychain library that is not built.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <dispatch/dispatch.h>
#include <Security/Security.h>
#include "../apple/OSX/libsecurity_codesigning/lib/CSCommon.h"

extern SecIdentityRef pd_SecIdentityCopyPreferredSet(CFStringRef name);
SecIdentityRef SecIdentityCopyPreferred(CFStringRef name, CFArrayRef keyUsage, CFArrayRef validIssuers)
{
    return pd_SecIdentityCopyPreferredSet(name);
}

// no trust settings are stored in any domain yet
// system roots carry no settings, which means trusted for every use, the other domains are empty
OSStatus SecTrustSettingsCopyTrustSettings(SecCertificateRef certRef, SecTrustSettingsDomain domain, CFArrayRef *trustSettings)
{
    if (trustSettings) *trustSettings = NULL;
    if (certRef == NULL || trustSettings == NULL) return errSecParam;
    if (domain != kSecTrustSettingsDomainSystem) return errSecItemNotFound;

    *trustSettings = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return errSecSuccess;
}


// trusted applications are macOS keychain ACL entries and the keychain library is not built,
// so the type exists for callers to compare against and no instance is made
static CFTypeID trustedApplicationTypeID;
static const CFRuntimeClass trustedApplicationClass = { 0, "SecTrustedApplication", NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void registerTrustedApplication(void)
{
    trustedApplicationTypeID = _CFRuntimeRegisterClass(&trustedApplicationClass);
}

CFTypeID SecTrustedApplicationGetTypeID(void)
{
    static dispatch_once_t once;

    dispatch_once(&once, ^{ registerTrustedApplication(); });
    return trustedApplicationTypeID;
}

OSStatus SecTrustedApplicationCopyRequirement(CFTypeRef appRef, SecRequirementRef *requirement)
{
    if (requirement) *requirement = NULL;
    return errSecUnimplemented;
}


const CFStringRef kSecGuestAttributeAudit = CFSTR("audit");
