// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The CFHost calls CFHTTPMessage.c leaves out: hosts made from an address, their names, the type ID,
// the NetDB error domain and the SSL settings keys apps link. Same host layout as CFHTTPMessage.c, a
// mutable dictionary with "name" and "addresses".
#include <CoreFoundation/CoreFoundation.h>

typedef CFMutableDictionaryRef CFHostRef;

const SInt32 kCFStreamErrorDomainNetDB = 12;

static const CFStringRef kName = CFSTR("name"), kAddresses = CFSTR("addresses");

CFHostRef CFHostCreateWithAddress(CFAllocatorRef allocator, CFDataRef addr)
{
    CFMutableDictionaryRef h;
    CFArrayRef a;

    if (addr == NULL)
        return NULL;
    h = CFDictionaryCreateMutable(allocator, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    a = CFArrayCreate(allocator, (const void **)&addr, 1, &kCFTypeArrayCallBacks);
    CFDictionarySetValue(h, kAddresses, a);
    CFRelease(a);
    return h;
}

CFArrayRef CFHostGetNames(CFHostRef host, Boolean *hasBeenResolved)
{
    CFStringRef name = host != NULL ? CFDictionaryGetValue(host, kName) : NULL;
    CFArrayRef a = NULL;

    if (hasBeenResolved != NULL)
        *hasBeenResolved = name != NULL;
    if (name == NULL)
        return NULL;
    // the array is owned by the host, as the Get rule says
    a = CFDictionaryGetValue(host, CFSTR("names"));
    if (a == NULL) {
        a = CFArrayCreate(NULL, (const void **)&name, 1, &kCFTypeArrayCallBacks);
        CFDictionarySetValue(host, CFSTR("names"), a);
        CFRelease(a);
    }
    return a;
}

CFTypeID CFHostGetTypeID(void)
{
    return CFDictionaryGetTypeID();
}

// SSL settings keys for kCFStreamPropertySSLSettings, the rest are in CFHTTPMessage.c
const CFStringRef kCFStreamSSLAllowsAnyRoot = CFSTR("kCFStreamSSLAllowsAnyRoot");
const CFStringRef kCFStreamSSLAllowsExpiredCertificates = CFSTR("kCFStreamSSLAllowsExpiredCertificates");
const CFStringRef kCFStreamSSLAllowsExpiredRoots = CFSTR("kCFStreamSSLAllowsExpiredRoots");
const CFStringRef kCFStreamSSLIsServer = CFSTR("kCFStreamSSLIsServer");
const CFStringRef kCFStreamSSLLevel = CFSTR("kCFStreamSSLLevel");
