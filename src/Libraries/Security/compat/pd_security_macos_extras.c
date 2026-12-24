// pd_security_macos_extras.c - SecTransform signing, certificate dates and the keychain odds and ends macOS apps call
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A transform is a dictionary of attributes. The sign and verify transforms sign INPUT with the key through
// SecKeyCreateSignature, a digest transform hashes INPUT, a read transform drains a read stream, and a group
// connects the OUTPUT of one transform to an input attribute of another and runs the chain to its last transform. Certificate values cover the validity dates only, other OIDs are left
// out of the result as macOS does for fields a certificate does not have. Identity preferences live in the
// process and are lost when it exits, there is no preference store behind them.

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <CommonCrypto/CommonDigest.h>

const CFStringRef kSecTransformInputAttributeName = CFSTR("INPUT");
const CFStringRef kSecInputIsAttributeName = CFSTR("INPUT_IS");
const CFStringRef kSecInputIsDigest = CFSTR("Digest");
const CFStringRef kSecPaddingKey = CFSTR("Padding");
const CFStringRef kSecPaddingPKCS1Key = CFSTR("PKCS1");
const CFStringRef kSecACLAuthorizationDecrypt = CFSTR("ACLAuthorizationDecrypt");
const CFStringRef kSecAttrAccess = CFSTR("acss");
const CFStringRef kSecOIDX509V1ValidityNotBefore = CFSTR("2.16.840.1.113741.2.1.1.1.6");
const CFStringRef kSecOIDX509V1ValidityNotAfter = CFSTR("2.16.840.1.113741.2.1.1.1.7");
const CFStringRef kSecOIDX509V1IssuerName = CFSTR("2.16.840.1.113741.2.1.1.1.5");
const CFStringRef kSecOIDX509V1SubjectName = CFSTR("2.16.840.1.113741.2.1.1.1.8");

extern CFAbsoluteTime SecCertificateNotValidBefore(SecCertificateRef certificate);
extern CFAbsoluteTime SecCertificateNotValidAfter(SecCertificateRef certificate);
extern const CFStringRef kSecPropertyKeyType, kSecPropertyKeyLabel, kSecPropertyKeyValue, kSecPropertyTypeDate;

extern const UInt8 *SecCertificateGetBytePtr(SecCertificateRef certificate);
extern CFIndex SecCertificateGetLength(SecCertificateRef certificate);

typedef CFTypeRef SecTransformRef;
static const CFStringRef kKeyAttr = CFSTR("PD_KEY");
static const CFStringRef kSigAttr = CFSTR("PD_SIGNATURE");

SecTransformRef SecSignTransformCreate(SecKeyRef key, CFErrorRef *error)
{
    if (error)
        *error = NULL;
    if (key == NULL) {
        if (error)
            *error = CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecParam, NULL);
        return NULL;
    }
    CFMutableDictionaryRef t = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(t, kKeyAttr, key);
    return t;
}

// verifies a signature over INPUT with the key: the result of executing is kCFBooleanTrue or kCFBooleanFalse
SecTransformRef SecVerifyTransformCreate(SecKeyRef key, CFDataRef signature, CFErrorRef *error)
{
    CFMutableDictionaryRef t = SecSignTransformCreate(key, error);

    if (t && signature)
        CFDictionarySetValue(t, kSigAttr, signature);
    else if (t) {
        CFRelease(t);
        t = NULL;
        if (error)
            *error = CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecParam, NULL);
    }
    return t;
}

Boolean SecTransformSetAttribute(SecTransformRef transform, CFStringRef name, CFTypeRef value, CFErrorRef *error)
{
    if (error)
        *error = NULL;
    if (transform == NULL || name == NULL) {
        if (error)
            *error = CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecParam, NULL);
        return false;
    }
    if (value)
        CFDictionarySetValue((CFMutableDictionaryRef)transform, name, value);
    else
        CFDictionaryRemoveValue((CFMutableDictionaryRef)transform, name);
    return true;
}

static CFTypeRef signTransformExecute(SecTransformRef transform, CFErrorRef *error)
{
    CFDictionaryRef t = transform;
    SecKeyRef key = t ? (SecKeyRef)CFDictionaryGetValue(t, kKeyAttr) : NULL;
    CFDataRef input = t ? CFDictionaryGetValue(t, kSecTransformInputAttributeName) : NULL;
    CFStringRef inputIs = t ? CFDictionaryGetValue(t, kSecInputIsAttributeName) : NULL;
    if (error)
        *error = NULL;
    if (key == NULL || input == NULL || CFGetTypeID(input) != CFDataGetTypeID()) {
        if (error)
            *error = CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecParam, NULL);
        return NULL;
    }
    Boolean digest = inputIs && CFEqual(inputIs, kSecInputIsDigest);
    Boolean rsa = SecKeyIsAlgorithmSupported(key, kSecKeyOperationTypeSign, kSecKeyAlgorithmRSASignatureDigestPKCS1v15Raw);
    SecKeyAlgorithm alg = rsa ? (digest ? kSecKeyAlgorithmRSASignatureDigestPKCS1v15Raw : kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA1)
                              : (digest ? kSecKeyAlgorithmECDSASignatureDigestX962 : kSecKeyAlgorithmECDSASignatureMessageX962SHA1);
    CFDataRef sig = CFDictionaryGetValue(t, kSigAttr);
    if (sig) {
        CFErrorRef e = NULL;
        Boolean ok = SecKeyVerifySignature(key, alg, input, sig, &e);

        if (e)
            CFRelease(e);
        return ok ? kCFBooleanTrue : kCFBooleanFalse;
    }
    return SecKeyCreateSignature(key, alg, input, error);
}

const CFStringRef kSecTransformOutputAttributeName = CFSTR("OUTPUT");
const CFStringRef kSecDigestMD5 = CFSTR("MD5");
const CFStringRef kSecDigestSHA1 = CFSTR("SHA-1");
const CFStringRef kSecDigestMD2 = CFSTR("MD2");
const CFStringRef kSecDigestMD4 = CFSTR("MD4");
const CFStringRef kSecDigestHMACMD5 = CFSTR("HMAC-MD5");
const CFStringRef kSecDigestHMACKeyAttribute = CFSTR("HMACKey");
const CFStringRef kSecModeCBCKey = CFSTR("CBC");
const CFStringRef kSecModeECBKey = CFSTR("ECB");
const CFStringRef kSecPaddingOAEPKey = CFSTR("OAEP");

// the older key types, by CSSM algorithm number like the others
const CFStringRef kSecAttrKeyTypeDES = CFSTR("14");
const CFStringRef kSecAttrKeyType3DES = CFSTR("17");
const CFStringRef kSecAttrKeyTypeRC2 = CFSTR("23");
const CFStringRef kSecAttrKeyTypeRC4 = CFSTR("25");
const CFStringRef kSecAttrRounds = CFSTR("rdnd");
extern const CFStringRef kSecDigestSHA2;

static const CFStringRef kKindAttr = CFSTR("PD_KIND");
static const CFStringRef kDigestAttr = CFSTR("PD_DIGEST");
static const CFStringRef kLengthAttr = CFSTR("PD_LENGTH");
static const CFStringRef kStreamAttr = CFSTR("PD_STREAM");
static const CFStringRef kMembersAttr = CFSTR("PD_MEMBERS");
static const CFStringRef kLinksAttr = CFSTR("PD_LINKS");

static CFMutableDictionaryRef newTransform(CFStringRef kind)
{
    CFMutableDictionaryRef t = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    CFDictionarySetValue(t, kKindAttr, kind);
    return t;
}

static void setParamError(CFErrorRef *error)
{
    if (error)
        *error = CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecParam, NULL);
}

SecTransformRef SecDigestTransformCreate(CFTypeRef digestType, CFIndex digestLength, CFErrorRef *error)
{
    CFMutableDictionaryRef t;
    CFTypeRef type = digestType != NULL ? digestType : kSecDigestSHA1;

    if (error)
        *error = NULL;
    Boolean sha2 = CFEqual(type, kSecDigestSHA2) && (digestLength == 0 || digestLength == 224 || digestLength == 256 || digestLength == 384 || digestLength == 512);

    if (!CFEqual(type, kSecDigestSHA1) && !CFEqual(type, kSecDigestMD5) && !sha2) {
        setParamError(error);
        return NULL;
    }
    t = newTransform(CFSTR("digest"));
    CFDictionarySetValue(t, kDigestAttr, type);
    CFIndex bits = digestLength;
    CFNumberRef length = CFNumberCreate(NULL, kCFNumberCFIndexType, &bits);

    CFDictionarySetValue(t, kLengthAttr, length);
    CFRelease(length);
    return t;
}

SecTransformRef SecTransformCreateReadTransformWithReadStream(CFReadStreamRef inputStream)
{
    CFMutableDictionaryRef t;

    if (inputStream == NULL)
        return NULL;
    t = newTransform(CFSTR("read"));
    CFDictionarySetValue(t, kStreamAttr, inputStream);
    return t;
}

CFTypeRef SecTransformGetAttribute(SecTransformRef transform, CFStringRef name)
{
    return transform != NULL && name != NULL ? CFDictionaryGetValue((CFDictionaryRef)transform, name) : NULL;
}

SecTransformRef SecTransformCreateGroupTransform(void)
{
    CFMutableDictionaryRef g = newTransform(CFSTR("group"));
    CFMutableArrayRef members = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    CFMutableArrayRef links = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);

    CFDictionarySetValue(g, kMembersAttr, members);
    CFDictionarySetValue(g, kLinksAttr, links);
    CFRelease(members);
    CFRelease(links);
    return g;
}

static void addMember(CFDictionaryRef group, CFTypeRef transform)
{
    CFMutableArrayRef members = (CFMutableArrayRef)CFDictionaryGetValue(group, kMembersAttr);

    if (!CFArrayContainsValue(members, CFRangeMake(0, CFArrayGetCount(members)), transform))
        CFArrayAppendValue(members, transform);
}

// the output attribute of the source feeds an attribute of the destination, both join the group
SecTransformRef SecTransformConnectTransforms(SecTransformRef source, CFStringRef sourceAttribute, SecTransformRef destination, CFStringRef destinationAttribute, SecTransformRef group, CFErrorRef *error)
{
    CFTypeRef keys[4] = { CFSTR("src"), CFSTR("srcAttr"), CFSTR("dst"), CFSTR("dstAttr") };
    CFTypeRef values[4] = { source, sourceAttribute, destination, destinationAttribute };
    CFDictionaryRef link;

    if (error)
        *error = NULL;
    if (source == NULL || destination == NULL || group == NULL || sourceAttribute == NULL || destinationAttribute == NULL) {
        setParamError(error);
        return NULL;
    }
    addMember(group, source);
    addMember(group, destination);
    link = CFDictionaryCreate(NULL, keys, values, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayAppendValue((CFMutableArrayRef)CFDictionaryGetValue(group, kLinksAttr), link);
    CFRelease(link);
    return group;
}

static CFDataRef drainStream(CFReadStreamRef stream, CFErrorRef *error)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    Boolean opened = CFReadStreamGetStatus(stream) == kCFStreamStatusNotOpen;
    UInt8 buffer[8192];
    CFIndex n;

    if (opened && !CFReadStreamOpen(stream)) {
        CFRelease(data);
        setParamError(error);
        return NULL;
    }
    while ((n = CFReadStreamRead(stream, buffer, sizeof buffer)) > 0)
        CFDataAppendBytes(data, buffer, n);
    if (opened)
        CFReadStreamClose(stream);
    if (n < 0) {
        CFRelease(data);
        setParamError(error);
        return NULL;
    }
    return data;
}

static CFDataRef digestOf(CFDictionaryRef t, CFDataRef input)
{
    CFTypeRef type = CFDictionaryGetValue(t, kDigestAttr);
    CFNumberRef lengthNumber = CFDictionaryGetValue(t, kLengthAttr);
    CFIndex bits = 0;
    unsigned char out[CC_SHA512_DIGEST_LENGTH];
    CFIndex size;
    const void *bytes = CFDataGetBytePtr(input);
    CC_LONG count = (CC_LONG)CFDataGetLength(input);

    if (lengthNumber)
        CFNumberGetValue(lengthNumber, kCFNumberCFIndexType, &bits);
    if (CFEqual(type, kSecDigestMD5)) {
        CC_MD5(bytes, count, out);
        size = CC_MD5_DIGEST_LENGTH;
    } else if (CFEqual(type, kSecDigestSHA2)) {
        switch (bits) {
        case 224: CC_SHA224(bytes, count, out); size = CC_SHA224_DIGEST_LENGTH; break;
        case 384: CC_SHA384(bytes, count, out); size = CC_SHA384_DIGEST_LENGTH; break;
        case 512: CC_SHA512(bytes, count, out); size = CC_SHA512_DIGEST_LENGTH; break;
        default: CC_SHA256(bytes, count, out); size = CC_SHA256_DIGEST_LENGTH; break;
        }
    } else {
        CC_SHA1(bytes, count, out);
        size = CC_SHA1_DIGEST_LENGTH;
    }
    return CFDataCreate(NULL, out, size);
}

static CFTypeRef evaluate(CFDictionaryRef group, CFDictionaryRef t, CFErrorRef *error);

// the value of an input attribute: what is connected to it, else what was set on the transform
static CFTypeRef inputValue(CFDictionaryRef group, CFDictionaryRef t, CFStringRef attribute, CFErrorRef *error, Boolean *owned)
{
    CFArrayRef links = group != NULL ? CFDictionaryGetValue(group, kLinksAttr) : NULL;

    *owned = false;
    for (CFIndex i = 0; links != NULL && i < CFArrayGetCount(links); i++) {
        CFDictionaryRef link = CFArrayGetValueAtIndex(links, i);

        if (CFDictionaryGetValue(link, CFSTR("dst")) == t && CFEqual(CFDictionaryGetValue(link, CFSTR("dstAttr")), attribute)) {
            *owned = true;
            return evaluate(group, CFDictionaryGetValue(link, CFSTR("src")), error);
        }
    }
    return CFDictionaryGetValue(t, attribute);
}

// the OUTPUT of a transform, a new reference
static CFTypeRef evaluate(CFDictionaryRef group, CFDictionaryRef t, CFErrorRef *error)
{
    CFStringRef kind = CFDictionaryGetValue(t, kKindAttr);

    if (kind != NULL && CFEqual(kind, CFSTR("read"))) {
        return drainStream((CFReadStreamRef)CFDictionaryGetValue(t, kStreamAttr), error);
    }
    if (kind != NULL && CFEqual(kind, CFSTR("digest"))) {
        Boolean owned;
        CFTypeRef input = inputValue(group, t, kSecTransformInputAttributeName, error, &owned);
        CFDataRef result = NULL;

        if (input != NULL && CFGetTypeID(input) == CFDataGetTypeID())
            result = digestOf(t, input);
        else
            setParamError(error);
        if (owned && input != NULL)
            CFRelease(input);
        return result;
    }
    return signTransformExecute(t, error);
}

CFTypeRef SecTransformExecute(SecTransformRef transform, CFErrorRef *error)
{
    CFDictionaryRef t = transform;
    CFStringRef kind = t != NULL ? CFDictionaryGetValue(t, kKindAttr) : NULL;

    if (error)
        *error = NULL;
    if (t == NULL) {
        setParamError(error);
        return NULL;
    }
    if (kind != NULL && CFEqual(kind, CFSTR("group"))) {
        CFArrayRef members = CFDictionaryGetValue(t, kMembersAttr);
        CFArrayRef links = CFDictionaryGetValue(t, kLinksAttr);

        // the transform nothing is connected from produces the group's result
        for (CFIndex i = 0; i < CFArrayGetCount(members); i++) {
            CFTypeRef member = CFArrayGetValueAtIndex(members, i);
            Boolean feeds = false;

            for (CFIndex j = 0; j < CFArrayGetCount(links); j++)
                if (CFDictionaryGetValue(CFArrayGetValueAtIndex(links, j), CFSTR("src")) == member)
                    feeds = true;
            if (!feeds)
                return evaluate(t, member, error);
        }
        setParamError(error);
        return NULL;
    }
    return evaluate(NULL, t, error);
}

// the validity dates as the date entries macOS lists, in the requested keys or all of ours
CFDictionaryRef SecCertificateCopyValues(SecCertificateRef certificate, CFArrayRef keys, CFErrorRef *error)
{
    if (error)
        *error = NULL;
    if (certificate == NULL) {
        if (error)
            *error = CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecParam, NULL);
        return NULL;
    }
    CFMutableDictionaryRef out = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const CFStringRef oids[2] = { kSecOIDX509V1ValidityNotBefore, kSecOIDX509V1ValidityNotAfter };
    const CFStringRef labels[2] = { CFSTR("Not Valid Before"), CFSTR("Not Valid After") };
    CFAbsoluteTime when[2] = { SecCertificateNotValidBefore(certificate), SecCertificateNotValidAfter(certificate) };
    for (int i = 0; i < 2; i++) {
        if (keys && !CFArrayContainsValue(keys, CFRangeMake(0, CFArrayGetCount(keys)), oids[i]))
            continue;
        CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &when[i]);
        CFTypeRef vk[3] = { kSecPropertyTypeDate, labels[i], n };
        CFStringRef kk[3] = { kSecPropertyKeyType, kSecPropertyKeyLabel, kSecPropertyKeyValue };
        CFDictionaryRef entry = CFDictionaryCreate(NULL, (const void **)kk, (const void **)vk, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(out, oids[i], entry);
        CFRelease(entry);
        CFRelease(n);
    }
    return out;
}

static pthread_mutex_t sPrefLock = PTHREAD_MUTEX_INITIALIZER;
static CFMutableDictionaryRef sPrefs;

OSStatus SecIdentitySetPreferred(SecIdentityRef identity, CFStringRef name, CFArrayRef keyUsage)
{
    if (name == NULL)
        return errSecParam;
    pthread_mutex_lock(&sPrefLock);
    if (sPrefs == NULL)
        sPrefs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (identity)
        CFDictionarySetValue(sPrefs, name, identity);
    else
        CFDictionaryRemoveValue(sPrefs, name);
    pthread_mutex_unlock(&sPrefLock);
    return errSecSuccess;
}

SecIdentityRef pd_SecIdentityCopyPreferredSet(CFStringRef name)
{
    SecIdentityRef r = NULL;
    pthread_mutex_lock(&sPrefLock);
    if (sPrefs && name && CFDictionaryContainsKey(sPrefs, name))
        r = (SecIdentityRef)CFRetain(CFDictionaryGetValue(sPrefs, name));
    pthread_mutex_unlock(&sPrefLock);
    return r;
}

// access objects carry no ACLs, so no ACL matches any authorization tag
OSStatus SecAccessCopyMatchingACLList(SecAccessRef accessRef, CFTypeRef authorizationTag, CFArrayRef *aclList)
{
    if (!accessRef || !aclList)
        return errSecParam;
    *aclList = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return errSecSuccess;
}

// a trusted application is its path as a string, NULL names the calling process
OSStatus SecTrustedApplicationCreateFromPath(const char *path, SecTrustedApplicationRef *app)
{
    struct stat st;
    if (!app)
        return errSecParam;
    if (path && stat(path, &st) != 0)
        return errSecParam;
    *app = (SecTrustedApplicationRef)CFStringCreateWithCString(NULL, path ? path : "", kCFStringEncodingUTF8);
    return errSecSuccess;
}

// legacy keychain searches: nothing is found, there are no keychains of identities or policies to search
OSStatus SecIdentitySearchCreate(CFTypeRef keychainOrArray, uint32_t keyUsage, void **searchRef)
{
    if (searchRef == NULL)
        return errSecParam;
    *searchRef = (void *)CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return errSecSuccess;
}

OSStatus SecIdentitySearchCopyNext(void *searchRef, SecIdentityRef *identity)
{
    if (identity)
        *identity = NULL;
    return searchRef && identity ? errSecItemNotFound : errSecParam;
}

OSStatus SecPolicySearchCreate(uint32_t certType, const void *oid, const void *value, void **searchRef)
{
    if (searchRef == NULL)
        return errSecParam;
    *searchRef = (void *)CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return errSecSuccess;
}

OSStatus SecPolicySearchCopyNext(void *searchRef, SecPolicyRef *policyRef)
{
    if (policyRef)
        *policyRef = NULL;
    return searchRef && policyRef ? errSecItemNotFound : errSecParam;
}

// the legacy import and export of keychain items is not offered
OSStatus SecKeychainItemExport(CFTypeRef keychainItemOrArray, int outputFormat, uint32_t flags, const void *keyParams,
                               CFDataRef *exportedData)
{
    if (exportedData)
        *exportedData = NULL;
    return errSecUnimplemented;
}

OSStatus SecKeychainItemImport(CFDataRef importedData, CFStringRef fileNameOrExtension, int *inputFormat, int *itemType,
                               uint32_t flags, const void *keyParams, SecKeychainRef importKeychain, CFArrayRef *outItems)
{
    if (outItems)
        *outItems = NULL;
    return errSecUnimplemented;
}

// the DER bytes stay owned by the certificate
OSStatus SecCertificateGetData(SecCertificateRef certificate, CSSM_DATA_PTR data)
{
    if (certificate == NULL || data == NULL)
        return errSecParam;
    data->Length = (uint32_t)SecCertificateGetLength(certificate);
    data->Data = (uint8_t *)SecCertificateGetBytePtr(certificate);
    return errSecSuccess;
}

OSStatus SecTrustGetResult(SecTrustRef trustRef, SecTrustResultType *result, CFArrayRef *certChain,
                         CSSM_TP_APPLE_EVIDENCE_INFO **statusChain)
{
    if (trustRef == NULL)
        return errSecParam;
    if (result)
        SecTrustGetTrustResult(trustRef, result);
    if (certChain) {
        CFMutableArrayRef a = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);

        for (CFIndex i = 0; i < SecTrustGetCertificateCount(trustRef); i++)
            CFArrayAppendValue(a, SecTrustGetCertificateAtIndex(trustRef, i));
        *certChain = a;
    }
    if (statusChain)
        *statusChain = NULL;
    return errSecSuccess;
}

// prints the code as the legacy CSSM error reporter does
void cssmPerror(const char *how, int32_t error)
{
    fprintf(stderr, "%s: CSSM error 0x%x\n", how ? how : "", (unsigned)error);
}

static CFDataRef base64Decode(const char *s, size_t n)
{
    CFMutableDataRef out = CFDataCreateMutable(NULL, 0);
    unsigned acc = 0;
    int bits = 0;

    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 :
                c == '+' ? 62 : c == '/' ? 63 : -1;

        if (v < 0)
            continue;
        acc = acc << 6 | (unsigned)v;
        bits += 6;
        if (bits >= 8) {
            UInt8 b = (UInt8)(acc >> (bits - 8));
            CFDataAppendBytes(out, &b, 1);
            bits -= 8;
        }
    }
    return out;
}

// certificates only, as one DER certificate or any number of PEM ones: other items are an unknown format. Nothing is
// added to importKeychain, the certificates are only returned
OSStatus SecItemImport(CFDataRef importedData, CFStringRef fileNameOrExtension, int *inputFormat, int *itemType, uint32_t flags,
                       const void *keyParams, SecKeychainRef importKeychain, CFArrayRef *outItems)
{
    CFMutableArrayRef items = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    const char *p = importedData ? (const char *)CFDataGetBytePtr(importedData) : NULL;
    CFIndex n = importedData ? CFDataGetLength(importedData) : 0;

    if (outItems)
        *outItems = NULL;
    if (p == NULL || n < 4) {
        CFRelease(items);
        return errSecParam;
    }
    if ((UInt8)p[0] == 0x30) {
        SecCertificateRef c = SecCertificateCreateWithData(NULL, importedData);

        if (c) {
            CFArrayAppendValue(items, c);
            CFRelease(c);
        }
    } else {
        const char *b = "-----BEGIN CERTIFICATE-----", *e = "-----END CERTIFICATE-----";
        const char *at = p, *end = p + n;

        while (at < end) {
            const char *s = memmem(at, end - at, b, strlen(b));
            const char *f = s ? memmem(s, end - s, e, strlen(e)) : NULL;

            if (!s || !f)
                break;
            CFDataRef der = base64Decode(s + strlen(b), (size_t)(f - s - strlen(b)));
            SecCertificateRef c = SecCertificateCreateWithData(NULL, der);

            if (c) {
                CFArrayAppendValue(items, c);
                CFRelease(c);
            }
            CFRelease(der);
            at = f + strlen(e);
        }
    }
    if (CFArrayGetCount(items) == 0) {
        CFRelease(items);
        return errSecUnknownFormat;
    }
    if (outItems)
        *outItems = items;
    else
        CFRelease(items);
    return errSecSuccess;
}

// the macOS form of the serial number call, with an error out-parameter
#if !defined(__arm64__)
CFDataRef SecCertificateCopySerialNumber(SecCertificateRef certificate, CFErrorRef *error)
{
    return SecCertificateCopySerialNumberData(certificate, error);
}
#endif

// the issuer name without its outer SEQUENCE header, as the normalized content form is
CFDataRef SecCertificateCopyNormalizedIssuerContent(SecCertificateRef certificate, CFErrorRef *error)
{
    extern CFDataRef SecCertificateCopyNormalizedIssuerSequence(SecCertificateRef certificate);
    CFDataRef seq = SecCertificateCopyNormalizedIssuerSequence(certificate);
    if (error)
        *error = NULL;
    if (seq == NULL)
        return NULL;
    const UInt8 *p = CFDataGetBytePtr(seq);
    CFIndex n = CFDataGetLength(seq), header = 2;
    if (n >= 2 && (p[1] & 0x80))
        header = 2 + (p[1] & 0x7f);
    CFDataRef content = n >= header ? CFDataCreate(NULL, p + header, n - header) : NULL;
    CFRelease(seq);
    return content;
}

OSStatus SecCertificateAddToKeychain(SecCertificateRef certificate, SecKeychainRef keychain)
{
    const void *keys[] = { kSecClass, kSecValueRef };
    const void *values[] = { kSecClassCertificate, certificate };
    CFDictionaryRef query = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    OSStatus status = SecItemAdd(query, NULL);
    CFRelease(query);
    return status;
}

// keychains here are named by their file, there is one on the search list
CFTypeID SecKeychainGetTypeID(void)
{
    return CFStringGetTypeID();
}

OSStatus SecKeychainCopySearchList(CFArrayRef *searchList)
{
    SecKeychainRef keychain = NULL;
    if (searchList == NULL)
        return errSecParam;
    OSStatus status = SecKeychainCopyDefault(&keychain);
    if (status != errSecSuccess)
        return status;
    *searchList = CFArrayCreate(NULL, (const void **)&keychain, 1, &kCFTypeArrayCallBacks);
    CFRelease(keychain);
    return errSecSuccess;
}

// there is no CSSM, so its handles and keys do not exist
OSStatus SecKeychainGetCSPHandle(SecKeychainRef keychain, CSSM_CSP_HANDLE *cspHandle)
{
    return errSecUnimplemented;
}

OSStatus SecKeyGetCSSMKey(SecKeyRef key, const CSSM_KEY **cssmKey)
{
    return errSecUnimplemented;
}

OSStatus SecKeyGetCredentials(SecKeyRef keyRef, CSSM_ACL_AUTHORIZATION_TAG operation, uint32_t credentialType,
                              const CSSM_ACCESS_CREDENTIALS **outCredentials)
{
    return errSecUnimplemented;
}

OSStatus SecTrustedApplicationCreateFromRequirement(const char *description, void *requirement, void **app)
{
    return errSecUnimplemented;
}

static CFErrorRef unimplemented(void)
{
    return CFErrorCreate(NULL, kCFErrorDomainOSStatus, errSecUnimplemented, NULL);
}

// symmetric keys and the encrypt and decrypt transforms need CSSM, so they fail the way an unsupported key type does
SecKeyRef SecKeyCreateFromData(CFDictionaryRef parameters, CFDataRef keyData, CFErrorRef *error)
{
    if (error)
        *error = unimplemented();
    return NULL;
}

SecKeyRef SecKeyGenerateSymmetric(CFDictionaryRef parameters, CFErrorRef *error)
{
    if (error)
        *error = unimplemented();
    return NULL;
}

SecTransformRef SecEncryptTransformCreate(SecKeyRef keyRef, CFErrorRef *error)
{
    if (error)
        *error = unimplemented();
    return NULL;
}

SecTransformRef SecDecryptTransformCreate(SecKeyRef keyRef, CFErrorRef *error)
{
    if (error)
        *error = unimplemented();
    return NULL;
}

SecKeyRef SecTrustCopyPublicKey(SecTrustRef trust)
{
    return trust ? SecTrustCopyKey(trust) : NULL;
}

CFStringRef SecCertificateCopyLongDescription(CFAllocatorRef allocator, SecCertificateRef certificate, CFErrorRef *error)
{
    if (error)
        *error = NULL;
    return certificate ? SecCertificateCopySubjectSummary(certificate) : NULL;
}

// the CSSM forms: a certificate from DER bytes works, handles into a CSSM module do not exist
typedef struct { size_t length; uint8_t *data; } PDCSSMData;

OSStatus SecCertificateCreateFromData(const PDCSSMData *data, uint32_t type, uint32_t encoding, SecCertificateRef *certificate)
{
    if (certificate == NULL || data == NULL || data->data == NULL)
        return errSecParam;
    CFDataRef der = CFDataCreate(NULL, data->data, (CFIndex)data->length);
    *certificate = der ? SecCertificateCreateWithData(NULL, der) : NULL;
    if (der)
        CFRelease(der);
    return *certificate ? errSecSuccess : errSecUnknownFormat;
}

OSStatus SecCertificateGetCLHandle(SecCertificateRef certificate, intptr_t *handle)
{
    if (handle)
        *handle = 0;
    return errSecUnimplemented;
}

OSStatus SecCertificateGetSubject(SecCertificateRef certificate, const void **subject)
{
    if (subject)
        *subject = NULL;
    return errSecUnimplemented;
}

OSStatus SecKeyGetCSPHandle(SecKeyRef key, intptr_t *handle)
{
    if (handle)
        *handle = 0;
    return errSecUnimplemented;
}

OSStatus SecIdentityCopyPreference(CFStringRef name, uint32_t keyUsage, CFArrayRef validIssuers, SecIdentityRef *identity)
{
    if (identity)
        *identity = NULL;
    return errSecItemNotFound;
}
