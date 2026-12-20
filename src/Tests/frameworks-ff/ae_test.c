// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include "common.h"

typedef uint32_t DescType, AEKeyword;
typedef struct { DescType descriptorType; void *dataHandle; } AEDesc;
extern int16_t AECreateAppleEvent(uint32_t, uint32_t, const AEDesc *, int16_t, int32_t, AEDesc *);
extern int16_t AEPutParamPtr(AEDesc *, AEKeyword, DescType, const void *, long);
extern int16_t AEGetParamPtr(const AEDesc *, AEKeyword, DescType, DescType *, void *, long, long *);
extern int16_t AEGetAttributePtr(const AEDesc *, AEKeyword, DescType, DescType *, void *, long, long *);
extern int16_t AECreateList(const void *, long, unsigned char, AEDesc *);
extern int16_t AEPutPtr(AEDesc *, long, DescType, const void *, long);
extern int16_t AECountItems(const AEDesc *, long *);
extern int16_t AEGetNthPtr(const AEDesc *, long, DescType, AEKeyword *, DescType *, void *, long, long *);
extern int16_t AEDisposeDesc(AEDesc *);

int main(void)
{
    AEDesc ev;
    CHECK(AECreateAppleEvent('aevt', 'odoc', NULL, -1, 0, &ev) == 0, "create event");
    DescType cls = 0;
    CHECK(AEGetAttributePtr(&ev, 'evcl', 'type', &cls, &cls, 4, NULL) == 0 && cls == 'aevt', "event class attribute");
    int16_t rid = 0;
    CHECK(AEGetAttributePtr(&ev, 'rtid', 'shor', NULL, &rid, 2, NULL) == 0 && rid == -1, "return id attribute");
    int32_t n = 123456, got = 0;
    DescType type = 0;
    long size = 0;
    CHECK(AEPutParamPtr(&ev, '----', 'long', &n, 4) == 0, "put a long");
    CHECK(AEGetParamPtr(&ev, '----', 'long', &type, &got, 4, &size) == 0 && got == n && size == 4, "get it back");
    int64_t wide = 0;
    CHECK(AEGetParamPtr(&ev, '----', 'comp', &type, &wide, 8, &size) == 0 && wide == n && size == 8, "coerced to a wide integer");
    char text[8];
    CHECK(AEGetParamPtr(&ev, '----', 'TEXT', &type, text, 8, &size) == -1700, "no coercion to text: errAECoercionFail");
    CHECK(AEGetParamPtr(&ev, 'xxxx', 'long', &type, &got, 4, &size) == -1701, "a missing parameter is errAEDescNotFound");

    AEDesc list;
    long count = 0;
    CHECK(AECreateList(NULL, 0, 0, &list) == 0 && AECountItems(&list, &count) == 0 && count == 0, "empty list");
    int32_t a = 1, b = 2;
    CHECK(AEPutPtr(&list, 0, 'long', &a, 4) == 0 && AEPutPtr(&list, 0, 'long', &b, 4) == 0 && AECountItems(&list, &count) == 0 && count == 2, "two items");
    AEKeyword key;
    CHECK(AEGetNthPtr(&list, 2, 'long', &key, &type, &got, 4, &size) == 0 && got == 2, "second item");
    CHECK(AEGetNthPtr(&list, 3, 'long', &key, &type, &got, 4, &size) == -1701, "third item is missing");
    AEDisposeDesc(&list);
    AEDisposeDesc(&ev);
    DONE("Apple events");
}
