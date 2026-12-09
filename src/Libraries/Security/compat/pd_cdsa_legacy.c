/*
 * pd_cdsa_legacy.c - the CSSM-era Security calls Apple's code signing engine still makes
 *
 * The engine asks the keychain library for certificate fields by OID, policies by OID, trust
 * parameters and CMS timestamps. Subject components are read from the certificate here. Policies
 * map to the current SecPolicy constructors. Extension fields are answered as present or not, trust settings and CMS timestamps
 * report that they are not there, which the engine treats as an absent field or an unsigned time.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <Security/SecPolicyPriv.h>
#include <Security/SecCertificatePriv.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern CFDataRef SecCertificateCopySubjectSequence(SecCertificateRef);

typedef struct { size_t Length; uint8_t *Data; } pd_cssm_data;
extern const pd_cssm_data CSSMOID_APPLE_TP_CODE_SIGNING;

// one DER element at p, its header length and content length
static int derElement(const uint8_t *p, const uint8_t *end, uint8_t *tag, size_t *hdr, size_t *len)
{
    if (end - p < 2)
        return 0;
    *tag = p[0];
    size_t l = p[1], h = 2;
    if (l & 0x80) {
        size_t n = l & 0x7f;
        if (n == 0 || n > 4 || (size_t)(end - p) < 2 + n)
            return 0;
        l = 0;
        for (size_t i = 0; i < n; i++)
            l = (l << 8) | p[2 + i];
        h += n;
    }
    if (l > (size_t)(end - p) - h)
        return 0;
    *hdr = h;
    *len = l;
    return 1;
}

OSStatus SecCertificateCopySubjectComponent(SecCertificateRef certificate, const pd_cssm_data *component, CFStringRef *result)
{
    if (result == NULL || component == NULL)
        return errSecParam;
    *result = NULL;
    CFDataRef subject = SecCertificateCopySubjectSequence(certificate);
    if (subject == NULL)
        return errSecInvalidCertificateRef;

    const uint8_t *p = CFDataGetBytePtr(subject), *end = p + CFDataGetLength(subject);
    uint8_t tag;
    size_t hdr, len;
    OSStatus status = errSecItemNotFound;

    if (derElement(p, end, &tag, &hdr, &len) && tag == 0x30) {
        p += hdr;
        end = p + len;
        while (p < end && status != errSecSuccess && derElement(p, end, &tag, &hdr, &len)) {
            const uint8_t *set = p + hdr, *setEnd = set + len;
            p = setEnd;
            uint8_t t2;
            size_t h2, l2;
            if (tag != 0x31 || !derElement(set, setEnd, &t2, &h2, &l2) || t2 != 0x30)
                continue;
            const uint8_t *atv = set + h2, *atvEnd = atv + l2;
            uint8_t ot, vt;
            size_t oh, ol, vh, vl;
            if (!derElement(atv, atvEnd, &ot, &oh, &ol) || ot != 0x06)
                continue;
            const uint8_t *oid = atv + oh, *val = oid + ol;
            if (!derElement(val, atvEnd, &vt, &vh, &vl))
                continue;
            if (ol == component->Length && memcmp(oid, component->Data, ol) == 0) {
                CFStringEncoding enc = (vt == 0x1e) ? kCFStringEncodingUTF16BE : (vt == 0x16 || vt == 0x13) ? kCFStringEncodingASCII : kCFStringEncodingUTF8;
                *result = CFStringCreateWithBytes(NULL, val + vh, vl, enc, false);
                status = *result ? errSecSuccess : errSecDecode;
            }
        }
    }
    CFRelease(subject);
    return status;
}

// an OID in DER content bytes as the dotted string SecCertificateCopyExtensionValue takes
static CFStringRef copyOIDString(const pd_cssm_data *oid)
{
    CFMutableStringRef text = CFStringCreateMutable(NULL, 0);
    uint64_t value = 0;

    for (size_t i = 0; i < oid->Length; i++) {
        uint8_t b = oid->Data[i];

        value = (value << 7) | (b & 0x7f);
        if (b & 0x80)
            continue;
        if (CFStringGetLength(text) == 0)
            CFStringAppendFormat(text, NULL, CFSTR("%u.%u"), value >= 80 ? 2u : (unsigned)(value / 40),
                value >= 80 ? (unsigned)(value - 80) : (unsigned)(value % 40));
        else
            CFStringAppendFormat(text, NULL, CFSTR(".%llu"), value);
        value = 0;
    }
    return text;
}

// a certificate extension is found by its OID and comes back as an empty field, which is all the engine asks:
// whether the field is there. Anything not an extension is not recognized
OSStatus SecCertificateCopyFirstFieldValue(SecCertificateRef certificate, const pd_cssm_data *field, pd_cssm_data **value)
{
    if (value)
        *value = NULL;
    if (certificate == NULL || field == NULL || value == NULL)
        return errSecParam;

    CFStringRef oid = copyOIDString(field);
    CFDataRef extension = SecCertificateCopyExtensionValue(certificate, oid, NULL);

    CFRelease(oid);
    if (extension == NULL)
        return errSecUnknownTag;
    CFRelease(extension);
    *value = calloc(1, sizeof(pd_cssm_data));
    return *value ? errSecSuccess : errSecAllocate;
}

OSStatus SecCertificateReleaseFirstFieldValue(SecCertificateRef certificate, const pd_cssm_data *field, pd_cssm_data *value)
{
    free(value);
    return errSecSuccess;
}

OSStatus SecCertificateCopyFieldValues(SecCertificateRef certificate, const pd_cssm_data *field, pd_cssm_data ***values)
{
    if (values)
        *values = NULL;
    return errSecUnimplemented;
}

OSStatus SecCertificateReleaseFieldValues(SecCertificateRef certificate, const pd_cssm_data *field, pd_cssm_data **values)
{
    return errSecSuccess;
}

OSStatus SecPolicyCopy(CSSM_CERT_TYPE certificateType, const CSSM_OID *policyOID, SecPolicyRef *policy)
{
    if (policy == NULL || policyOID == NULL)
        return errSecParam;
    if (policyOID->Length == CSSMOID_APPLE_TP_CODE_SIGNING.Length &&
        memcmp(policyOID->Data, CSSMOID_APPLE_TP_CODE_SIGNING.Data, policyOID->Length) == 0)
        *policy = SecPolicyCreateCodeSigning();
    else
        *policy = SecPolicyCreateBasicX509();
    return *policy ? errSecSuccess : errSecAllocate;
}

SecPolicyRef SecPolicyCreateWithOID(CFTypeRef policyOID)
{
    return SecPolicyCreateBasicX509();
}

OSStatus SecPolicySetValue(SecPolicyRef policy, const CSSM_DATA *value)
{
    return errSecSuccess;
}

// the engine passes an empty anchor array with the implicit anchors action, meaning the system roots.
// SecTrust reads an empty array as no anchors at all, so that case turns the system roots back on.
OSStatus pd_SecTrustSetAnchorCertificates(SecTrustRef trust, CFArrayRef anchors)
{
    if (anchors != NULL && CFArrayGetCount(anchors) == 0)
        return SecTrustSetAnchorCertificatesOnly(trust, false);
    return SecTrustSetAnchorCertificates(trust, anchors);
}

// the trust parameters of CSSM's TP actions have no counterpart, revocation checking is a policy option
OSStatus SecTrustSetParameters(SecTrustRef trust, uint32_t action, CFDataRef actionData)
{
    return errSecSuccess;
}

OSStatus SecTrustSetKeychains(SecTrustRef trust, CFTypeRef keychainOrArray)
{
    return errSecSuccess;
}

OSStatus SecTrustGetCssmResultCode(SecTrustRef trust, OSStatus *resultCode)
{
    if (resultCode)
        *resultCode = errSecSuccess;
    return errSecSuccess;
}

OSStatus SecKeychainErrFromOSStatus(OSStatus status)
{
    return status;
}

// no trust settings are stored, so none match
OSStatus SecTrustSettingsEvaluateCert(CFStringRef certHashStr, const pd_cssm_data *policyOID, const char *policyString,
    uint32_t policyStringLen, uint32_t keyUsage, bool isRootCert, int *foundDomain, int32_t **allowedErrors,
    uint32_t *numAllowedErrors, int *resultType, bool *foundMatchingEntry, bool *foundAnyEntry)
{
    if (allowedErrors)
        *allowedErrors = NULL;
    if (numAllowedErrors)
        *numAllowedErrors = 0;
    if (foundMatchingEntry)
        *foundMatchingEntry = false;
    if (foundAnyEntry)
        *foundAnyEntry = false;
    return errSecSuccess;
}

OSStatus CMSDecoderCopySignerSigningTime(void *decoder, size_t signerIndex, CFAbsoluteTime *signingTime)
{
    return errSecSigningTimeMissing;
}

OSStatus CMSDecoderCopySignerTimestamp(void *decoder, size_t signerIndex, CFAbsoluteTime *timestamp)
{
    return errSecTimestampMissing;
}

OSStatus CMSDecoderCopySignerTimestampCertificates(void *decoder, size_t signerIndex, CFArrayRef *certificateRefs)
{
    if (certificateRefs)
        *certificateRefs = NULL;
    return errSecUnimplemented;
}

OSStatus CMSDecoderSetSearchKeychain(void *decoder, CFTypeRef keychainOrArray)
{
    return errSecSuccess;
}
