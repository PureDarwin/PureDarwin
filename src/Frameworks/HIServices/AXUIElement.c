// AXUIElement.c - the accessibility client API: other apps' elements can not be reached, this process is never trusted
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// AXValue wraps the geometry types callers pass as attribute values

#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <pthread.h>
#include <string.h>
#include <sys/types.h>

typedef int32_t AXError;
enum {
    kAXErrorSuccess = 0,
    kAXErrorIllegalArgument = -25201,
    kAXErrorCannotComplete = -25204,
    kAXErrorAPIDisabled = -25211,
};

// kAXValueCGPointType, CGSize, CGRect, CFRange, AXError
enum { kAXValueIllegalType = 0 };
static const size_t kValueSizes[] = { 0, 16, 16, 32, 16, 4 };

const CFStringRef kAXTrustedCheckOptionPrompt = CFSTR("AXTrustedCheckOptionPrompt");

typedef struct __AXUIElement {
    CFRuntimeBase base;
    pid_t pid;
} *AXUIElementRef;

typedef struct __AXValue {
    CFRuntimeBase base;
    uint32_t type;
    uint8_t bytes[32];
} *AXValueRef;

typedef struct __AXObserver *AXObserverRef;

static CFTypeID sElementType, sValueType;

static Boolean elementEqual(CFTypeRef a, CFTypeRef b)
{
    return ((AXUIElementRef)a)->pid == ((AXUIElementRef)b)->pid;
}

static Boolean valueEqual(CFTypeRef a, CFTypeRef b)
{
    AXValueRef x = (AXValueRef)a, y = (AXValueRef)b;
    return x->type == y->type && memcmp(x->bytes, y->bytes, sizeof(x->bytes)) == 0;
}

static const CFRuntimeClass sElementClass = { 0, "AXUIElement", NULL, NULL, NULL, elementEqual, NULL, NULL, NULL };
static const CFRuntimeClass sValueClass = { 0, "AXValue", NULL, NULL, NULL, valueEqual, NULL, NULL, NULL };

static void registerClasses(void)
{
    sElementType = _CFRuntimeRegisterClass(&sElementClass);
    sValueType = _CFRuntimeRegisterClass(&sValueClass);
}

static pthread_once_t sOnce = PTHREAD_ONCE_INIT;

CFTypeID AXUIElementGetTypeID(void)
{
    pthread_once(&sOnce, registerClasses);
    return sElementType;
}

CFTypeID AXValueGetTypeID(void)
{
    pthread_once(&sOnce, registerClasses);
    return sValueType;
}

Boolean AXIsProcessTrustedWithOptions(CFDictionaryRef options)
{
    return false;
}

// no accessibility client is ever granted control here, with or without options
Boolean AXIsProcessTrusted(void)
{
    return AXIsProcessTrustedWithOptions(NULL);
}

// the process whose accessibility request is being served: requests are never served here, so none
pid_t _AXGetClientForCurrentRequestUntrusted(void)
{
    return 0;
}

AXUIElementRef AXUIElementCreateApplication(pid_t pid)
{
    AXUIElementRef e = (AXUIElementRef)_CFRuntimeCreateInstance(NULL, AXUIElementGetTypeID(),
                                                                sizeof(*e) - sizeof(CFRuntimeBase), NULL);
    if (e)
        e->pid = pid;
    return e;
}

AXUIElementRef AXUIElementCreateSystemWide(void)
{
    return AXUIElementCreateApplication(0);
}

AXError AXUIElementCopyMultipleAttributeValues(AXUIElementRef element, CFArrayRef attributes, uint32_t options, CFArrayRef *values)
{
    (void)element; (void)attributes; (void)options;
    if (values)
        *values = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXUIElementCopyAttributeNames(AXUIElementRef element, CFArrayRef *names)
{
    if (names)
        *names = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXUIElementCopyAttributeValue(AXUIElementRef element, CFStringRef attribute, CFTypeRef *value)
{
    if (value)
        *value = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXUIElementCopyParameterizedAttributeNames(AXUIElementRef element, CFArrayRef *names)
{
    if (names)
        *names = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXUIElementCopyParameterizedAttributeValue(AXUIElementRef element, CFStringRef attribute, CFTypeRef parameter,
                                                   CFTypeRef *value)
{
    if (value)
        *value = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXUIElementSetAttributeValue(AXUIElementRef element, CFStringRef attribute, CFTypeRef value)
{
    return kAXErrorAPIDisabled;
}

AXError AXUIElementCopyActionNames(AXUIElementRef element, CFArrayRef *names)
{
    if (names)
        *names = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXUIElementPerformAction(AXUIElementRef element, CFStringRef action)
{
    return kAXErrorAPIDisabled;
}

AXError AXObserverCreateWithInfoCallback(pid_t application, void *callback, AXObserverRef *observer)
{
    if (observer)
        *observer = NULL;
    return kAXErrorAPIDisabled;
}

AXError AXObserverAddNotification(AXObserverRef observer, AXUIElementRef element, CFStringRef notification, void *refcon)
{
    return kAXErrorAPIDisabled;
}

CFRunLoopSourceRef AXObserverGetRunLoopSource(AXObserverRef observer)
{
    return NULL;
}

AXValueRef AXValueCreate(uint32_t type, const void *value)
{
    if (type == kAXValueIllegalType || type >= sizeof(kValueSizes) / sizeof(kValueSizes[0]) || value == NULL)
        return NULL;
    AXValueRef v = (AXValueRef)_CFRuntimeCreateInstance(NULL, AXValueGetTypeID(), sizeof(*v) - sizeof(CFRuntimeBase), NULL);
    if (v) {
        v->type = type;
        memcpy(v->bytes, value, kValueSizes[type]);
    }
    return v;
}

uint32_t AXValueGetType(AXValueRef value)
{
    return value ? value->type : kAXValueIllegalType;
}

Boolean AXValueGetValue(AXValueRef value, uint32_t type, void *out)
{
    if (value == NULL || out == NULL || value->type != type)
        return false;
    memcpy(out, value->bytes, kValueSizes[type]);
    return true;
}

// the process manager keeps no daemon flag
int32_t SetApplicationIsDaemon(Boolean isDaemon)
{
    return 0;
}

AXError AXObserverCreate(pid_t application, void (*callback)(AXObserverRef, AXUIElementRef, CFStringRef, void *), AXObserverRef *observer)
{
    if (observer)
        *observer = NULL;
    return kAXErrorAPIDisabled;
}
