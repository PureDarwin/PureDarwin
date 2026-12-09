// AEDescriptors.c - Apple event descriptors and handler tables inside one process, there is no event manager to send through
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// a descriptor's handle points at its bytes, an Apple event's at a dictionary of parameter descriptors

#include <CoreFoundation/CoreFoundation.h>
#include <MacTypes.h>
#include <ctype.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t DescType, AEKeyword, AEEventClass, AEEventID;
typedef char **Handle;
typedef struct AEDesc {
    DescType descriptorType;
    Handle dataHandle;
} AEDesc;
typedef AEDesc AppleEvent, AEAddressDesc, AEDescList;
typedef struct {
    uint32_t fError;
    uint32_t fErrorPos;
} AEBuildError;
typedef OSErr (*AEEventHandlerProcPtr)(const AppleEvent *event, AppleEvent *reply, void *refcon);

enum {
    procNotFound = -600,
    memFullErr = -108,
    paramErr = -50,
    unimpErr = -4,
    errAECoercionFail = -1700,
    errAEDescNotFound = -1701,
    errAEWrongDataType = -1703,
    errAENotAEDesc = -1704,
    errAEHandlerNotFound = -1717,
    typeNull = 'null',
    typeAppleEvent = 'aevt',
    typeAEList = 'list',
    typeWildCard = '****',
    typeType = 'type',
    typeSInt16 = 'shor',
    typeSInt32 = 'long',
    typeUInt32 = 'magn',
    typeSInt64 = 'comp',
    keyEventClassAttr = 'evcl',
    keyEventIDAttr = 'evid',
    keyTransactionIDAttr = 'tran',
    keyReturnIDAttr = 'rtid',
    keyAddressAttr = 'addr',
};

struct event {
    AEEventClass eventClass;
    AEEventID eventID;
    CFMutableDictionaryRef params;
    CFMutableDictionaryRef attrs;   // address, return and transaction ids, stored like params
};

static Handle newHandle(const void *bytes, size_t size, size_t extra)
{
    Handle h = malloc(sizeof(char *));
    char *p = malloc(size + extra + sizeof(size_t));
    if (h == NULL || p == NULL) {
        free(h);
        free(p);
        return NULL;
    }
    memcpy(p, &size, sizeof(size_t));
    if (bytes)
        memcpy(p + sizeof(size_t), bytes, size);
    *h = p + sizeof(size_t);
    return h;
}

static size_t handleSize(Handle h)
{
    size_t size;
    memcpy(&size, *h - sizeof(size_t), sizeof(size_t));
    return size;
}

OSErr AECreateDesc(DescType type, const void *data, long size, AEDesc *result)
{
    result->descriptorType = typeNull;
    result->dataHandle = NULL;
    if (type == typeNull)
        return noErr;
    Handle h = newHandle(data, size > 0 ? (size_t)size : 0, 0);
    if (h == NULL)
        return memFullErr;
    result->descriptorType = type;
    result->dataHandle = h;
    return noErr;
}

OSErr AEDisposeDesc(AEDesc *desc)
{
    if (desc == NULL || desc->dataHandle == NULL)
        return noErr;
    if (desc->descriptorType == typeAppleEvent) {
        struct event *e = *(struct event **)*desc->dataHandle;
        CFRelease(e->params);
        CFRelease(e->attrs);
        free(e);
    }
    free(*desc->dataHandle - sizeof(size_t));
    free(desc->dataHandle);
    desc->descriptorType = typeNull;
    desc->dataHandle = NULL;
    return noErr;
}

// an entry is its type then its bytes
static void putAttr(struct event *e, AEKeyword key, DescType type, const void *bytes, size_t size)
{
    CFMutableDataRef d = CFDataCreateMutable(NULL, 0);
    CFDataAppendBytes(d, (const UInt8 *)&type, sizeof(type));
    CFDataAppendBytes(d, bytes, size);
    CFDictionarySetValue(e->attrs, (const void *)(uintptr_t)key, d);
    CFRelease(d);
}

OSErr AECreateAppleEvent(AEEventClass eventClass, AEEventID eventID, const AEAddressDesc *target, int16_t returnID,
                         int32_t transactionID, AppleEvent *result)
{
    struct event *e = calloc(1, sizeof(*e));
    if (e == NULL)
        return memFullErr;
    e->eventClass = eventClass;
    e->eventID = eventID;
    e->params = CFDictionaryCreateMutable(NULL, 0, NULL, &kCFTypeDictionaryValueCallBacks);
    e->attrs = CFDictionaryCreateMutable(NULL, 0, NULL, &kCFTypeDictionaryValueCallBacks);
    OSErr err = AECreateDesc(typeAppleEvent, &e, sizeof(e), result);
    if (err != noErr) {
        CFRelease(e->params);
        CFRelease(e->attrs);
        free(e);
        return err;
    }
    int32_t tid = transactionID;
    int16_t rid = returnID;
    putAttr(e, keyEventClassAttr, typeType, &eventClass, sizeof(eventClass));
    putAttr(e, keyEventIDAttr, typeType, &eventID, sizeof(eventID));
    putAttr(e, keyTransactionIDAttr, typeSInt32, &tid, sizeof(tid));
    putAttr(e, keyReturnIDAttr, typeSInt16, &rid, sizeof(rid));
    if (target && target->dataHandle)
        putAttr(e, keyAddressAttr, target->descriptorType, *target->dataHandle, handleSize(target->dataHandle));
    return noErr;
}

OSStatus AEBuildAppleEvent(AEEventClass eventClass, AEEventID eventID, DescType addressType,
                           const void *addressData, long addressLength, int16_t returnID, int32_t transactionID,
                           AppleEvent *result, AEBuildError *error, const char *paramsFmt, ...)
{
    if (error)
        *error = (AEBuildError){0};
    if (result == NULL)
        return paramErr;
    *result = (AppleEvent){typeNull, NULL};
    if (addressLength < 0 || (addressLength > 0 && addressData == NULL))
        return paramErr;

    // Empty formats need only the event attributes established by AECreateAppleEvent.
    // Formatted parameters require the AEBuild descriptor parser.
    if (paramsFmt) {
        while (isspace((unsigned char)*paramsFmt))
            paramsFmt++;
        if (*paramsFmt)
            return unimpErr;
    }

    AEAddressDesc target;
    OSErr err = AECreateDesc(addressType, addressData, addressLength, &target);
    if (err == noErr) {
        err = AECreateAppleEvent(eventClass, eventID, &target, returnID, transactionID, result);
        AEDisposeDesc(&target);
    }
    return err;
}

static struct event *eventOf(const AppleEvent *event)
{
    return event && event->descriptorType == typeAppleEvent && event->dataHandle ? *(struct event **)*event->dataHandle : NULL;
}

// a parameter is stored as its type then its bytes
OSErr AEPutParamDesc(AppleEvent *event, AEKeyword keyword, const AEDesc *desc)
{
    struct event *e = eventOf(event);
    if (e == NULL || desc == NULL)
        return errAEDescNotFound;
    CFMutableDataRef d = CFDataCreateMutable(NULL, 0);
    CFDataAppendBytes(d, (const UInt8 *)&desc->descriptorType, sizeof(DescType));
    if (desc->dataHandle)
        CFDataAppendBytes(d, (const UInt8 *)*desc->dataHandle, handleSize(desc->dataHandle));
    CFDictionarySetValue(e->params, (const void *)(uintptr_t)keyword, d);
    CFRelease(d);
    return noErr;
}

// integers coerce among themselves, nothing else does: anything else is errAECoercionFail
static int64_t intValue(DescType type, const void *p, Boolean *ok)
{
    *ok = true;
    switch (type) {
    case typeSInt16: { int16_t v; memcpy(&v, p, sizeof v); return v; }
    case typeSInt32: { int32_t v; memcpy(&v, p, sizeof v); return v; }
    case typeUInt32: { uint32_t v; memcpy(&v, p, sizeof v); return v; }
    case typeSInt64: { int64_t v; memcpy(&v, p, sizeof v); return v; }
    }
    *ok = false;
    return 0;
}

static OSErr coerceBytes(DescType from, const void *bytes, size_t size, DescType to, void **out, size_t *outSize)
{
    Boolean ok;
    size_t want = to == typeSInt16 ? 2 : to == typeSInt64 ? 8 : 4;
    if (to == typeWildCard || to == from) {
        *out = malloc(size ? size : 1);
        if (*out == NULL)
            return memFullErr;
        memcpy(*out, bytes, size);
        *outSize = size;
        return noErr;
    }
    if (to != typeSInt16 && to != typeSInt32 && to != typeUInt32 && to != typeSInt64)
        return errAECoercionFail;
    size_t have = from == typeSInt16 ? 2 : from == typeSInt64 ? 8 : 4;
    if (size < have)
        return errAECoercionFail;
    int64_t v = intValue(from, bytes, &ok);
    if (!ok)
        return errAECoercionFail;
    *out = malloc(want);
    if (*out == NULL)
        return memFullErr;
    switch (to) {
    case typeSInt16: { int16_t x = (int16_t)v; memcpy(*out, &x, want); break; }
    case typeSInt32: { int32_t x = (int32_t)v; memcpy(*out, &x, want); break; }
    case typeUInt32: { uint32_t x = (uint32_t)v; memcpy(*out, &x, want); break; }
    default: memcpy(*out, &v, want); break;
    }
    *outSize = want;
    return noErr;
}

static OSErr descFromEntry(CFDataRef d, DescType desiredType, AEDesc *result)
{
    DescType type;
    memcpy(&type, CFDataGetBytePtr(d), sizeof(type));
    void *bytes;
    size_t size;
    OSErr err = coerceBytes(type, CFDataGetBytePtr(d) + sizeof(type), CFDataGetLength(d) - sizeof(type), desiredType, &bytes, &size);
    if (err != noErr)
        return err;
    err = AECreateDesc(desiredType == typeWildCard ? type : desiredType, bytes, (long)size, result);
    free(bytes);
    return err;
}

OSErr AEGetParamDesc(const AppleEvent *event, AEKeyword keyword, DescType desiredType, AEDesc *result)
{
    struct event *e = eventOf(event);
    CFDataRef d = e ? CFDictionaryGetValue(e->params, (const void *)(uintptr_t)keyword) : NULL;
    result->descriptorType = typeNull;
    result->dataHandle = NULL;
    if (d == NULL)
        return errAEDescNotFound;
    return descFromEntry(d, desiredType, result);
}

// copies what fits, actualSize is the full size so a caller can retry with a bigger buffer
static OSErr copyOut(CFDataRef d, DescType desiredType, DescType *actualType, void *buffer, long maxSize, long *actualSize)
{
    AEDesc tmp;
    OSErr err = descFromEntry(d, desiredType, &tmp);
    if (err != noErr)
        return err;
    long size = (long)handleSize(tmp.dataHandle);
    if (actualType)
        *actualType = tmp.descriptorType;
    if (actualSize)
        *actualSize = size;
    if (buffer && maxSize > 0)
        memcpy(buffer, *tmp.dataHandle, size < maxSize ? size : maxSize);
    AEDisposeDesc(&tmp);
    return noErr;
}

OSErr AEGetParamPtr(const AppleEvent *event, AEKeyword keyword, DescType desiredType, DescType *actualType, void *dataPtr,
                    long maximumSize, long *actualSize)
{
    struct event *e = eventOf(event);
    if (e == NULL)
        return errAENotAEDesc;
    CFDataRef d = CFDictionaryGetValue(e->params, (const void *)(uintptr_t)keyword);
    return d ? copyOut(d, desiredType, actualType, dataPtr, maximumSize, actualSize) : errAEDescNotFound;
}

OSErr AEPutParamPtr(AppleEvent *event, AEKeyword keyword, DescType typeCode, const void *dataPtr, long dataSize)
{
    AEDesc d;
    OSErr err = AECreateDesc(typeCode, dataPtr, dataSize, &d);
    if (err != noErr)
        return err;
    err = AEPutParamDesc(event, keyword, &d);
    AEDisposeDesc(&d);
    return err;
}

OSErr AEGetAttributePtr(const AppleEvent *event, AEKeyword keyword, DescType desiredType, DescType *actualType, void *dataPtr,
                        long maximumSize, long *actualSize)
{
    struct event *e = eventOf(event);
    if (e == NULL)
        return errAENotAEDesc;
    CFDataRef d = CFDictionaryGetValue(e->attrs, (const void *)(uintptr_t)keyword);
    return d ? copyOut(d, desiredType, actualType, dataPtr, maximumSize, actualSize) : errAEDescNotFound;
}

OSErr AEGetAttributeDesc(const AppleEvent *event, AEKeyword keyword, DescType desiredType, AEDesc *result)
{
    struct event *e = eventOf(event);
    result->descriptorType = typeNull;
    result->dataHandle = NULL;
    if (e == NULL)
        return errAENotAEDesc;
    CFDataRef d = CFDictionaryGetValue(e->attrs, (const void *)(uintptr_t)keyword);
    return d ? descFromEntry(d, desiredType, result) : errAEDescNotFound;
}

OSErr AECoerceDesc(const AEDesc *desc, DescType toType, AEDesc *result)
{
    result->descriptorType = typeNull;
    result->dataHandle = NULL;
    if (desc == NULL || desc->dataHandle == NULL || desc->descriptorType == typeAppleEvent)
        return errAENotAEDesc;
    void *bytes;
    size_t size;
    OSErr err = coerceBytes(desc->descriptorType, *desc->dataHandle, handleSize(desc->dataHandle), toType, &bytes, &size);
    if (err != noErr)
        return err;
    err = AECreateDesc(toType == typeWildCard ? desc->descriptorType : toType, bytes, (long)size, result);
    free(bytes);
    return err;
}

long AEGetDescDataSize(const AEDesc *desc)
{
    return desc && desc->dataHandle ? (long)handleSize(desc->dataHandle) : 0;
}

OSErr AEGetDescData(const AEDesc *desc, void *dataPtr, long maximumSize)
{
    if (desc == NULL || desc->dataHandle == NULL)
        return errAENotAEDesc;
    size_t size = handleSize(desc->dataHandle);
    memcpy(dataPtr, *desc->dataHandle, size < (size_t)maximumSize ? size : (size_t)maximumSize);
    return noErr;
}

// a list holds its items back to back as type, size, bytes
static Boolean listWalk(const AEDesc *list, long index, long *count, const UInt8 **item, DescType *type, uint32_t *size)
{
    const UInt8 *p = (const UInt8 *)*list->dataHandle, *end = p + handleSize(list->dataHandle);
    long n = 0;
    while (p + 8 <= end) {
        DescType t;
        uint32_t sz;
        memcpy(&t, p, 4);
        memcpy(&sz, p + 4, 4);
        if (p + 8 + sz > end)
            break;
        n++;
        if (n == index) {
            *item = p + 8;
            *type = t;
            *size = sz;
        }
        p += 8 + sz;
    }
    *count = n;
    return index >= 1 && index <= n;
}

OSErr AECreateList(const void *factoringPtr, long factoredSize, unsigned char isRecord, AEDescList *resultList)
{
    return AECreateDesc(typeAEList, NULL, 0, resultList);
}

OSErr AECountItems(const AEDescList *theAEDescList, long *theCount)
{
    if (theAEDescList == NULL || theCount == NULL || theAEDescList->descriptorType != typeAEList || theAEDescList->dataHandle == NULL)
        return errAEWrongDataType;
    const UInt8 *item;
    DescType t;
    uint32_t sz;
    listWalk(theAEDescList, 0, theCount, &item, &t, &sz);
    return noErr;
}

OSErr AEPutPtr(AEDescList *theAEDescList, long index, DescType typeCode, const void *dataPtr, long dataSize)
{
    if (theAEDescList == NULL || theAEDescList->descriptorType != typeAEList || theAEDescList->dataHandle == NULL)
        return errAEWrongDataType;
    long count;
    const UInt8 *item;
    DescType t;
    uint32_t sz;
    listWalk(theAEDescList, 0, &count, &item, &t, &sz);
    if (index < 1 || index > count + 1)
        index = count + 1;
    size_t old = handleSize(theAEDescList->dataHandle), at = old;
    if (index <= count) {
        listWalk(theAEDescList, index, &count, &item, &t, &sz);
        at = (size_t)(item - 8 - (const UInt8 *)*theAEDescList->dataHandle);
    }
    uint32_t n = (uint32_t)dataSize;
    Handle h = newHandle(NULL, old + 8 + n, 0);
    if (h == NULL)
        return memFullErr;
    memcpy(*h, *theAEDescList->dataHandle, at);
    memcpy(*h + at, &typeCode, 4);
    memcpy(*h + at + 4, &n, 4);
    if (n)
        memcpy(*h + at + 8, dataPtr, n);
    memcpy(*h + at + 8 + n, *theAEDescList->dataHandle + at, old - at);
    free(*theAEDescList->dataHandle - sizeof(size_t));
    free(theAEDescList->dataHandle);
    theAEDescList->dataHandle = h;
    return noErr;
}

OSErr AEPutDesc(AEDescList *theAEDescList, long index, const AEDesc *theAEDesc)
{
    if (theAEDesc == NULL || theAEDesc->descriptorType == typeAppleEvent)
        return errAENotAEDesc;
    return AEPutPtr(theAEDescList, index, theAEDesc->descriptorType, theAEDesc->dataHandle ? *theAEDesc->dataHandle : NULL,
                    AEGetDescDataSize(theAEDesc));
}

OSErr AEGetNthPtr(const AEDescList *theAEDescList, long index, DescType desiredType, AEKeyword *theAEKeyword, DescType *typeCode,
                  void *dataPtr, long maximumSize, long *actualSize)
{
    if (theAEDescList == NULL || theAEDescList->descriptorType != typeAEList || theAEDescList->dataHandle == NULL)
        return errAEWrongDataType;
    long count;
    const UInt8 *item = NULL;
    DescType t = 0;
    uint32_t sz = 0;
    if (!listWalk(theAEDescList, index, &count, &item, &t, &sz))
        return errAEDescNotFound;
    if (theAEKeyword)
        *theAEKeyword = typeWildCard;
    void *bytes;
    size_t size;
    OSErr err = coerceBytes(t, item, sz, desiredType, &bytes, &size);
    if (err != noErr)
        return err;
    if (typeCode)
        *typeCode = desiredType == typeWildCard ? t : desiredType;
    if (actualSize)
        *actualSize = (long)size;
    if (dataPtr && maximumSize > 0)
        memcpy(dataPtr, bytes, size < (size_t)maximumSize ? size : (size_t)maximumSize);
    free(bytes);
    return noErr;
}

OSErr AEGetNthDesc(const AEDescList *theAEDescList, long index, DescType desiredType, AEKeyword *theAEKeyword, AEDesc *result)
{
    result->descriptorType = typeNull;
    result->dataHandle = NULL;
    if (theAEDescList == NULL || theAEDescList->descriptorType != typeAEList || theAEDescList->dataHandle == NULL)
        return errAEWrongDataType;
    long count;
    const UInt8 *item = NULL;
    DescType t = 0;
    uint32_t sz = 0;
    if (!listWalk(theAEDescList, index, &count, &item, &t, &sz))
        return errAEDescNotFound;
    if (theAEKeyword)
        *theAEKeyword = typeWildCard;
    void *bytes;
    size_t size;
    OSErr err = coerceBytes(t, item, sz, desiredType, &bytes, &size);
    if (err != noErr)
        return err;
    err = AECreateDesc(desiredType == typeWildCard ? t : desiredType, bytes, (long)size, result);
    free(bytes);
    return err;
}

struct handler {
    struct handler *next;
    AEEventClass eventClass;
    AEEventID eventID;
    AEEventHandlerProcPtr proc;
    void *refcon;
};

static struct handler *sHandlers;
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;

OSErr AEInstallEventHandler(AEEventClass eventClass, AEEventID eventID, AEEventHandlerProcPtr proc, void *refcon,
                            unsigned char isSysHandler)
{
    struct handler *h = calloc(1, sizeof(*h));
    if (h == NULL)
        return memFullErr;
    *h = (struct handler){ NULL, eventClass, eventID, proc, refcon };
    pthread_mutex_lock(&sLock);
    h->next = sHandlers;
    sHandlers = h;
    pthread_mutex_unlock(&sLock);
    return noErr;
}

OSErr AERemoveEventHandler(AEEventClass eventClass, AEEventID eventID, AEEventHandlerProcPtr proc, unsigned char isSysHandler)
{
    OSErr err = errAEHandlerNotFound;
    pthread_mutex_lock(&sLock);
    for (struct handler **p = &sHandlers; *p; p = &(*p)->next) {
        struct handler *h = *p;
        if (h->eventClass == eventClass && h->eventID == eventID && (proc == NULL || h->proc == proc)) {
            *p = h->next;
            free(h);
            err = noErr;
            break;
        }
    }
    pthread_mutex_unlock(&sLock);
    return err;
}

// events can not reach another process
OSErr AESendMessage(const AppleEvent *event, AppleEvent *reply, int32_t sendMode, long timeOutInTicks)
{
    if (reply) {
        reply->descriptorType = typeNull;
        reply->dataHandle = NULL;
    }
    return procNotFound;
}

// a copy of the descriptor with its own bytes, an Apple event holds a live parameter table and is not copied
OSErr AEDuplicateDesc(const AEDesc *theAEDesc, AEDesc *result)
{
    result->descriptorType = typeNull;
    result->dataHandle = NULL;
    if (theAEDesc == NULL || theAEDesc->descriptorType == typeAppleEvent)
        return errAENotAEDesc;
    return AECreateDesc(theAEDesc->descriptorType, theAEDesc->dataHandle ? *theAEDesc->dataHandle : NULL, AEGetDescDataSize(theAEDesc), result);
}

void AEInitializeDesc(AEDesc *desc)
{
    desc->descriptorType = typeNull;
    desc->dataHandle = NULL;
}

// records are built as lists here, so only a descriptor typed as a record is one
Boolean AECheckIsRecord(const AEDesc *theDesc)
{
    return theDesc != NULL && theDesc->descriptorType == 'reco';
}

OSErr AEDeleteParam(AppleEvent *theAppleEvent, AEKeyword theAEKeyword)
{
    struct event *e = eventOf(theAppleEvent);
    if (e == NULL)
        return errAENotAEDesc;
    if (!CFDictionaryContainsKey(e->params, (const void *)(uintptr_t)theAEKeyword))
        return errAEDescNotFound;
    CFDictionaryRemoveValue(e->params, (const void *)(uintptr_t)theAEKeyword);
    return noErr;
}

OSErr AESizeOfParam(const AppleEvent *theAppleEvent, AEKeyword theAEKeyword, DescType *typeCode, long *dataSize)
{
    struct event *e = eventOf(theAppleEvent);
    if (e == NULL)
        return errAENotAEDesc;
    CFDataRef d = CFDictionaryGetValue(e->params, (const void *)(uintptr_t)theAEKeyword);
    if (d == NULL)
        return errAEDescNotFound;
    if (typeCode)
        memcpy(typeCode, CFDataGetBytePtr(d), sizeof(DescType));
    if (dataSize)
        *dataSize = CFDataGetLength(d) - (long)sizeof(DescType);
    return noErr;
}

// special handlers (object accessors, coercions) are kept by keyword and handed back, nothing dispatches to them
struct special {
    struct special *next;
    AEKeyword keyword;
    void *handler;
};
static struct special *sSpecials;

OSErr AEInstallSpecialHandler(AEKeyword functionClass, void *handler, unsigned char isSysHandler)
{
    struct special *s = calloc(1, sizeof(*s));
    if (s == NULL)
        return memFullErr;
    pthread_mutex_lock(&sLock);
    *s = (struct special){ sSpecials, functionClass, handler };
    sSpecials = s;
    pthread_mutex_unlock(&sLock);
    return noErr;
}

OSErr AEGetSpecialHandler(AEKeyword functionClass, void **handler, unsigned char isSysHandler)
{
    OSErr err = errAEHandlerNotFound;
    pthread_mutex_lock(&sLock);
    for (struct special *s = sSpecials; s; s = s->next)
        if (s->keyword == functionClass) {
            if (handler)
                *handler = s->handler;
            err = noErr;
            break;
        }
    pthread_mutex_unlock(&sLock);
    return err;
}

OSErr AERemoveSpecialHandler(AEKeyword functionClass, void *handler, unsigned char isSysHandler)
{
    OSErr err = errAEHandlerNotFound;
    pthread_mutex_lock(&sLock);
    for (struct special **p = &sSpecials; *p; p = &(*p)->next)
        if ((*p)->keyword == functionClass && (handler == NULL || (*p)->handler == handler)) {
            struct special *s = *p;
            *p = s->next;
            free(s);
            err = noErr;
            break;
        }
    pthread_mutex_unlock(&sLock);
    return err;
}

// the object support library needs no setup
OSErr AEObjectInit(void)
{
    return noErr;
}

// an object specifier is a list of its class, container, key form and key data, typed 'obj '
OSErr CreateObjSpecifier(DescType desiredClass, AEDesc *theContainer, DescType keyForm, AEDesc *keyData, Boolean disposeInputs,
                         AEDesc *objSpecifier)
{
    long n = 0;
    OSErr err = AECreateList(NULL, 0, 1, objSpecifier);
    if (err == noErr)
        err = AEPutPtr(objSpecifier, ++n, typeType, &desiredClass, sizeof(desiredClass));
    if (err == noErr && theContainer)
        err = AEPutDesc(objSpecifier, ++n, theContainer);
    if (err == noErr)
        err = AEPutPtr(objSpecifier, ++n, 'enum', &keyForm, sizeof(keyForm));
    if (err == noErr && keyData)
        err = AEPutDesc(objSpecifier, ++n, keyData);
    if (err == noErr)
        objSpecifier->descriptorType = 'obj ';
    if (disposeInputs) {
        AEDisposeDesc(theContainer);
        AEDisposeDesc(keyData);
    }
    return err;
}
