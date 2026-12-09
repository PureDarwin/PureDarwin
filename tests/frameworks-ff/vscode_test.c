// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include "common.h"

#define FW(n) "/System/Library/Frameworks/" n ".framework/" n
static void *load(const char *p) { return dlopen(p, RTLD_NOW); }

int main(void)
{
    void *sm = load(FW("ServiceManagement")), *gss = load(FW("GSS")), *sec = load(FW("Security"));
    load(FW("AuthenticationServices")); load(FW("WebKit")); load(FW("QuickLookThumbnailing")); load(FW("SecurityInterface"));
    CFArrayRef (*copyJobs)(CFStringRef) = sm ? dlsym(sm, "SMCopyAllJobDictionaries") : NULL;
    Boolean (*loginItem)(CFStringRef, Boolean) = sm ? dlsym(sm, "SMLoginItemSetEnabled") : NULL;
    CFStringRef *userDomain = sm ? dlsym(sm, "kSMDomainUserLaunchd") : NULL;
    CFArrayRef jobs = copyJobs && userDomain ? copyJobs(*userDomain) : NULL;
    CHECK(jobs && CFArrayGetCount(jobs) == 0, "a known launchd domain lists no jobs");
    CHECK(copyJobs && copyJobs(CFSTR("nope")) == NULL, "an unknown domain gives NULL");
    CHECK(loginItem && !loginItem(CFSTR("com.example.helper"), true), "no login item is enabled");

    void *(*credName)(void *) = gss ? dlsym(gss, "GSSCredentialCopyName") : NULL;
    unsigned (*credLife)(void *) = gss ? dlsym(gss, "GSSCredentialGetLifetime") : NULL;
    CHECK(credName && credName(NULL) == NULL && credLife && credLife(NULL) == 0, "no GSS credential has a name or lifetime");
    CHECK(gss && dlsym(gss, "__gss_krb5_mechanism_oid_desc") && dlsym(gss, "gss_iter_creds"), "krb5 OID and credential iteration exist");

    CHECK(objc_getClass("ASWebAuthenticationSession") != NULL, "ASWebAuthenticationSession exists");
    id s = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("ASWebAuthenticationSession"), sel_registerName("alloc"));
    s = ((id (*)(id, SEL, id, id, id))objc_msgSend)(s, sel_registerName("initWithURL:callbackURLScheme:completionHandler:"), NULL, NULL, NULL);
    CHECK(s && !((BOOL (*)(id, SEL))objc_msgSend)(s, sel_registerName("start")), "a web authentication session can not start");
    id store = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("WKWebsiteDataStore"), sel_registerName("defaultDataStore"));
    CHECK(store && ((BOOL (*)(id, SEL))objc_msgSend)(store, sel_registerName("isPersistent")), "default WK data store is persistent");
    CHECK(objc_getClass("QLThumbnailGenerator") && objc_getClass("QLThumbnailGenerationRequest"), "QL thumbnail classes exist");
    CHECK(objc_getClass("SFChooseIdentityPanel") != NULL, "SFChooseIdentityPanel exists");

    OSStatus (*openKc)(const char *, void **) = sec ? dlsym(sec, "SecKeychainOpen") : NULL;
    OSStatus (*domainKc)(int, void **) = sec ? dlsym(sec, "SecKeychainCopyDomainDefault") : NULL;
    void *kc = NULL;
    CHECK(domainKc && domainKc(0, &kc) == 0 && kc, "domain default keychain");
    CHECK(openKc && openKc("/tmp/other.keychain", &kc) == -25294, "another keychain is not found");
    OSStatus (*trustedApp)(const char *, void **) = sec ? dlsym(sec, "SecTrustedApplicationCreateFromPath") : NULL;
    void *app = NULL;
    CHECK(trustedApp && trustedApp("/bin/sh", &app) == 0 && app, "trusted application from a path");
    CHECK(trustedApp && trustedApp("/no/such/app", &app) != 0, "no trusted application for a missing path");
    CFTypeRef (*exec)(CFTypeRef, CFErrorRef *) = sec ? dlsym(sec, "SecTransformExecute") : NULL;
    CFErrorRef err = NULL;
    CHECK(exec && exec(NULL, &err) == NULL && err, "executing no transform is an error");
    CHECK(sec && dlsym(sec, "kSecOIDX509V1ValidityNotAfter") && dlsym(sec, "SecCertificateCopyValues") && dlsym(sec, "SecIdentitySetPreferred"), "certificate values and identity preferences exist");
    DONE("VSCodium imports");
}
