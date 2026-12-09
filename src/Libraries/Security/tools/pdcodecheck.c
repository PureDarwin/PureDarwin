/*
 * pdcodecheck - checks the code signature of a program or bundle with Security
 *
 * pdcodecheck [-i] path [flags]: path is checked with SecStaticCodeCheckValidity under the flags, a number,
 * and its signing identifier and certificate count printed. With -i the trust engine runs in this
 * process, as in pdtlscheck, for a system with no trustd to ask.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include "../apple/OSX/libsecurity_codesigning/lib/CSCommon.h"
#include "../apple/OSX/libsecurity_codesigning/lib/SecStaticCode.h"
#include "../apple/OSX/libsecurity_codesigning/lib/SecCode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void trustd_init(CFURLRef home_dir);

int main(int argc, char *argv[])
{
    int inProcess = argc > 1 && strcmp(argv[1], "-i") == 0;
    const char *path = argc > 1 + inProcess ? argv[1 + inProcess] : NULL;
    SecCSFlags flags = argc > 2 + inProcess ? (SecCSFlags)strtoul(argv[2 + inProcess], NULL, 0) : kSecCSDefaultFlags;
    SecStaticCodeRef code = NULL;
    CFDictionaryRef info = NULL;
    OSStatus status;

    if (path == NULL) {
        fprintf(stderr, "usage: pdcodecheck [-i] path [flags]\n");
        return 2;
    }
    if (inProcess)
        trustd_init(NULL);

    CFStringRef string = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, string, kCFURLPOSIXPathStyle, false);

    status = SecStaticCodeCreateWithPath(url, kSecCSDefaultFlags, &code);
    printf("create: %d\n", (int)status);
    if (status)
        return 1;
    status = SecStaticCodeCheckValidity(code, flags, NULL);
    printf("validity: %d\n", (int)status);
    if (SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info) == errSecSuccess && info) {
        char text[256] = "";
        CFStringRef identifier = CFDictionaryGetValue(info, kSecCodeInfoIdentifier);
        CFArrayRef certificates = CFDictionaryGetValue(info, kSecCodeInfoCertificates);

        if (identifier)
            CFStringGetCString(identifier, text, sizeof text, kCFStringEncodingUTF8);
        printf("identifier: %s\ncertificates: %ld\n", text, certificates ? (long)CFArrayGetCount(certificates) : 0L);
    }
    return status ? 1 : 0;
}
