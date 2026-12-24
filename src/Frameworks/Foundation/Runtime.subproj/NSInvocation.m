/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSInvocation.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>
#include <stdlib.h>
#include <ffi.h>

static const char *_skipQualifiers(const char *type) {
    while (*type != '\0' && strchr("rnNoORVA", *type) != NULL)
        type++;
    return type;
}

static const char *_skipDigits(const char *type) {
    while (*type >= '0' && *type <= '9')
        type++;
    return type;
}

/* past a quoted name if there is one: an object's class, or a struct's field */
static const char *_skipName(const char *type) {
    const char *end = *type == '"' ? strchr(type + 1, '"') : NULL;

    return end != NULL ? end + 1 : type;
}

/* past the bracket that closes the one at `type`, quoted names may hold brackets */
static const char *_skipBrackets(const char *type) {
    int depth = 0;

    while (*type != '\0') {
        const char *after = _skipName(type);

        if (after != type) {
            type = after;
            continue;
        }
        if (strchr("{([<", *type) != NULL)
            depth++;
        else if (strchr("})]>", *type) != NULL)
            depth--;
        type++;
        if (depth == 0)
            break;
    }
    return type;
}

/* Returns the position just past the type starting at `type`, descending into
 * struct/union/array bodies. */
static const char *_skipType(const char *type) {
    type = _skipQualifiers(type);
    switch (*type) {
        case '\0':
            return type;
        case '{':
        case '(':
        case '[':
            return _skipBrackets(type);
        case '^':
            return _skipType(type + 1);
        case '@':
            /* a block is "@?" or "@?<v@?>" with its signature, an object may name its class */
            if (type[1] == '?')
                return type[2] == '<' ? _skipBrackets(type + 2) : type + 2;
            return _skipName(type + 1);
        case 'b':
            return _skipDigits(type + 1);
        default:
            return type + 1;
    }
}

/* the first member of a struct or union, or the closing bracket when the encoding lists none */
static const char *_firstMember(const char *type) {
    char close = *type == '{' ? '}' : ')';

    while (*type != '\0' && *type != '=' && *type != close)
        type++;
    return *type == '=' ? _skipName(type + 1) : type;
}

static BOOL _isMember(const char *type) {
    return *type != '\0' && *type != '}' && *type != ')';
}

enum { PDFloats = 1, PDDoubles = 2, PDLongDoubles = 4, PDOthers = 8 };

/* What scalars lie in the bytes [start, end) of a value of this type at offset, unions count all their members. */
static int _kindsInBytes(const char *type, size_t offset, size_t start, size_t end) {
    NSUInteger size = 0, align = 1;
    int kinds = 0;

    type = _skipQualifiers(type);
    NSGetSizeAndAlignment(type, &size, &align);
    if (offset >= end || offset + size <= start)
        return 0;
    if (*type == '[') {
        const char *element = _skipDigits(type + 1);
        NSUInteger step = 0;

        NSGetSizeAndAlignment(element, &step, NULL);
        for (size_t at = 0; step > 0 && at < size && offset + at < end; at += step)
            kinds |= _kindsInBytes(element, offset + at, start, end);
        return kinds;
    }
    if (*type == '{' || *type == '(') {
        BOOL isStruct = *type == '{';
        size_t at = 0;

        for (const char *member = _firstMember(type); _isMember(member); member = _skipName(_skipType(member))) {
            NSGetSizeAndAlignment(member, &size, &align);
            if (isStruct && align > 1)
                at = (at + align - 1) & ~(size_t)(align - 1);
            kinds |= _kindsInBytes(member, offset + at, start, end);
            if (isStruct)
                at += size;
        }
        return kinds;
    }
    if (*type == 'D')
        return sizeof(long double) == sizeof(double) ? PDDoubles : PDLongDoubles;
    return *type == 'f' ? PDFloats : *type == 'd' ? PDDoubles : PDOthers;
}

/* one that comes back on the x87 stack, in a struct or not */
static BOOL _isOnlyLongDouble(const char *type) {
    NSUInteger size = 0;

    NSGetSizeAndAlignment(type, &size, NULL);
    return size == sizeof(long double) && _kindsInBytes(type, 0, 0, size) == PDLongDoubles;
}

/* For NSForwarding.m: the registers a value goes in as an argument or result, 'i' for a general one and 'f' for a
 * vector one, "" when it goes in memory. Room for five characters. *part is how much of the value each one holds. */
__attribute__((visibility("hidden")))
void __NSRegistersOfType(const char *type, char *registers, size_t *part) {
    NSUInteger size = 0;
    int count = 0;

    NSGetSizeAndAlignment(type, &size, NULL);
    *part = 8;
#if defined(__x86_64__)
    /* System V: two eightbytes at most, each in a vector register when only floating point lies in it */
    for (size_t at = 0; size <= 16 && at < size; at += 8) {
        int kinds = _kindsInBytes(type, 0, at, at + 8);

        if (kinds & PDLongDoubles) {
            count = 0;
            break;
        }
        registers[count++] = kinds & PDOthers ? 'i' : 'f';
    }
#else
    /* AAPCS64: one to four floating point members of one type, else two words at most */
    int kinds = _kindsInBytes(type, 0, 0, size);
    size_t width = kinds == PDFloats ? sizeof(float) : sizeof(double);

    if ((kinds == PDFloats || kinds == PDDoubles) && size <= 4 * width) {
        for (*part = width; (size_t)count < size / width; count++)
            registers[count] = 'f';
    } else if (size <= 16) {
        for (size_t at = 0; at < size; at += 8)
            registers[count++] = 'i';
    }
#endif
    registers[count] = '\0';
}

static ffi_type *_ffiTypeForEncoding(const char *type);

typedef struct {
    ffi_type **items;
    size_t count, capacity;
} _FFIElements;

static void _addElement(_FFIElements *elements, ffi_type *type) {
    if (elements->count + 1 >= elements->capacity) {
        elements->capacity = elements->capacity ? elements->capacity * 2 : 8;
        elements->items = reallocf(elements->items, elements->capacity * sizeof(ffi_type *));
        if (elements->items == NULL)
            [NSException raise:NSMallocException format:@"no memory for the types of a call"];
    }
    elements->items[elements->count++] = type;
    elements->items[elements->count] = NULL;
}

/* libffi has no unions: pieces as wide as the alignment, floating point where every member has that there */
static void _addUnion(_FFIElements *elements, const char *type, size_t size, size_t align) {
    size_t step = align > 0 ? align : 1;

    for (size_t at = 0; at < size; at += step) {
        int kinds = _kindsInBytes(type, 0, at, at + step);
        ffi_type *piece = step == 1 ? &ffi_type_uint8 : step == 2 ? &ffi_type_uint16 : step == 4 ? &ffi_type_uint32 : &ffi_type_uint64;

        if (step == 16)
            piece = &ffi_type_longdouble;
        else if (step == 4 && kinds == PDFloats)
            piece = &ffi_type_float;
#if defined(__x86_64__)
        else if (step == 8 && (kinds & PDOthers) == 0)
#else
        else if (step == 8 && kinds == PDDoubles)
#endif
            piece = &ffi_type_double;
        _addElement(elements, piece);
    }
}

/* the members of a struct, an array counts as that many of them */
static void _addMember(_FFIElements *elements, const char *type) {
    type = _skipQualifiers(type);
    if (*type == '[') {
        for (long count = strtol(type + 1, NULL, 10); count > 0; count--)
            _addMember(elements, _skipDigits(type + 1));
    } else if (*type == 'b') {
        NSUInteger size = 0;

        NSGetSizeAndAlignment(type, &size, NULL);
        while (size-- > 0)
            _addElement(elements, &ffi_type_uint8);
    } else {
        _addElement(elements, _ffiTypeForEncoding(type));
    }
}

/* Made for one call, _freeFFIType takes it back. */
static ffi_type *_ffiAggregate(const char *type) {
    NSUInteger size = 0, align = 1;
    _FFIElements elements = { NULL, 0, 0 };
    ffi_type *result = calloc(1, sizeof(ffi_type));

    if (result == NULL)
        [NSException raise:NSMallocException format:@"no memory for the types of a call"];
    NSGetSizeAndAlignment(type, &size, &align);
    result->type = FFI_TYPE_STRUCT;
    if (size > 64) {
        /* always in memory, so libffi needs the size and no members */
        result->size = size;
        result->alignment = (unsigned short)align;
        _addElement(&elements, &ffi_type_uint8);
    } else if (*type == '(') {
        _addUnion(&elements, type, size, align);
    } else {
        for (const char *member = _firstMember(type); _isMember(member); member = _skipName(_skipType(member)))
            _addMember(&elements, member);
    }
    if (elements.items == NULL)
        elements.items = calloc(1, sizeof(ffi_type *));
    result->elements = elements.items;
    return result;
}

static void _freeFFIType(ffi_type *type) {
    if (type == NULL || type->type != FFI_TYPE_STRUCT)
        return;
    for (ffi_type **element = type->elements; element != NULL && *element != NULL; element++)
        _freeFFIType(*element);
    free(type->elements);
    free(type);
}

static ffi_type *_ffiTypeForEncoding(const char *type) {
    type = _skipQualifiers(type);
    switch (*type) {
        case 'c': return &ffi_type_sint8;
        case 'C': return &ffi_type_uint8;
        case 's': return &ffi_type_sint16;
        case 'S': return &ffi_type_uint16;
        case 'i': return &ffi_type_sint32;
        case 'I': return &ffi_type_uint32;
        case 'l': return &ffi_type_sint32;
        case 'L': return &ffi_type_uint32;
        case 'q': return &ffi_type_sint64;
        case 'Q': return &ffi_type_uint64;
        case 'f': return &ffi_type_float;
        case 'd': return &ffi_type_double;
        case 'D': return &ffi_type_longdouble;
        case 'B': return &ffi_type_uint8;
        case 'v': return &ffi_type_void;
        case '{':
        case '(': return _ffiAggregate(type);
        /* objects, selectors, pointers, and an array, which as an argument is one */
        default:  return &ffi_type_pointer;
    }
}

static void _sizeAndAlignOfEncoding(const char *type, size_t *sizeOut, size_t *alignOut) {
    NSUInteger size = 0;
    NSUInteger align = 0;

    NSGetSizeAndAlignment(type, &size, &align);
    *sizeOut = (size_t)size;
    *alignOut = (size_t)align;
}

@implementation NSMethodSignature

+ (NSMethodSignature *)signatureWithObjCTypes:(const char *)types {
    if (types == NULL || *types == '\0') {
        return nil;
    }

    NSMethodSignature *signature = [[[self alloc] init] autorelease];

    signature->_types = strdup(types);

    /* First encoding is the return type; the rest are arguments, each possibly
     * followed by a stack offset we do not use. */
    const char *cursor = signature->_types;

    signature->_isOneway = (strchr(types, 'V') != NULL && *types == 'V');

    const char *returnStart = cursor;
    const char *returnEnd = _skipType(cursor);
    size_t returnBytes = (size_t)(returnEnd - returnStart);

    signature->_returnType = malloc(returnBytes + 1);
    memcpy(signature->_returnType, returnStart, returnBytes);
    signature->_returnType[returnBytes] = '\0';

    size_t returnSize = 0;
    size_t returnAlign = 0;

    _sizeAndAlignOfEncoding(signature->_returnType, &returnSize, &returnAlign);
    signature->_returnLength = (*signature->_returnType == 'v') ? 0 : returnSize;

    cursor = _skipDigits(returnEnd);

    /* Count arguments first so the tables can be sized exactly. */
    NSUInteger count = 0;
    const char *counting = cursor;

    while (*counting != '\0') {
        counting = _skipDigits(_skipType(counting));
        count++;
    }

    signature->_argumentCount = count;
    signature->_argumentTypes = calloc(count > 0 ? count : 1, sizeof(char *));
    signature->_argumentOffsets = calloc(count > 0 ? count : 1, sizeof(NSUInteger));
    signature->_argumentSizes = calloc(count > 0 ? count : 1, sizeof(NSUInteger));

    size_t offset = 0;

    for (NSUInteger i = 0; i < count; i++) {
        const char *start = cursor;
        const char *end = _skipType(cursor);
        size_t bytes = (size_t)(end - start);

        signature->_argumentTypes[i] = malloc(bytes + 1);
        memcpy(signature->_argumentTypes[i], start, bytes);
        signature->_argumentTypes[i][bytes] = '\0';

        size_t size = 0;
        size_t align = 0;

        _sizeAndAlignOfEncoding(signature->_argumentTypes[i], &size, &align);
        if (align == 0) {
            align = sizeof(void *);
        }
        if (size == 0) {
            size = sizeof(void *);
        }

        offset = (offset + align - 1) & ~(align - 1);
        signature->_argumentOffsets[i] = offset;
        signature->_argumentSizes[i] = size;
        offset += size;

        cursor = _skipDigits(end);
    }

    signature->_frameLength = (offset + sizeof(void *) - 1) & ~(sizeof(void *) - 1);
    return signature;
}

- (void)dealloc {
    for (NSUInteger i = 0; i < _argumentCount; i++) {
        free(_argumentTypes[i]);
    }
    free(_argumentTypes);
    free(_argumentOffsets);
    free(_argumentSizes);
    free(_returnType);
    free(_types);
    [super dealloc];
}

- (NSUInteger)numberOfArguments {
    return _argumentCount;
}

- (const char *)getArgumentTypeAtIndex:(NSUInteger)index {
    if (index >= _argumentCount) {
        [NSException raise:NSInvalidArgumentException
                    format:@"argument index %lu out of range (%lu arguments)",
                           (unsigned long)index, (unsigned long)_argumentCount];
        return NULL;
    }
    return _argumentTypes[index];
}

- (const char *)methodReturnType {
    return _returnType;
}

- (NSUInteger)methodReturnLength {
    return _returnLength;
}

- (NSUInteger)frameLength {
    return _frameLength;
}

- (BOOL)isOneway {
    return _isOneway;
}

- (NSUInteger)_offsetOfArgumentAtIndex:(NSUInteger)index {
    return (index < _argumentCount) ? _argumentOffsets[index] : 0;
}

- (NSUInteger)_sizeOfArgumentAtIndex:(NSUInteger)index {
    return (index < _argumentCount) ? _argumentSizes[index] : 0;
}

- (const char *)_types {
    return _types;
}

@end

@implementation NSInvocation

+ (NSInvocation *)invocationWithMethodSignature:(NSMethodSignature *)signature {
    if (signature == nil) {
        [NSException raise:NSInvalidArgumentException
                    format:@"NSInvocation requires a method signature"];
        return nil;
    }

    NSInvocation *invocation = [[[self alloc] init] autorelease];

    invocation->_signature = [signature retain];
    invocation->_frame = calloc(1, [signature frameLength] + sizeof(void *));

    NSUInteger returnLength = [signature methodReturnLength];

    invocation->_returnValue = calloc(1, returnLength > 0 ? returnLength : sizeof(void *));
    return invocation;
}

- (void)dealloc {
    if (_argumentsRetained) {
        NSUInteger count = [_signature numberOfArguments];

        for (NSUInteger i = 0; i < count; i++) {
            const char *type = [_signature getArgumentTypeAtIndex:i];

            if (*type == '@') {
                id object = nil;

                [self getArgument:&object atIndex:(NSInteger)i];
                [object release];
            }
        }
    }
    [_signature release];
    free(_frame);
    free(_returnValue);
    [super dealloc];
}

- (NSMethodSignature *)methodSignature {
    return _signature;
}

- (id)target {
    id target = nil;

    [self getArgument:&target atIndex:0];
    return target;
}

- (void)setTarget:(id)target {
    [self setArgument:&target atIndex:0];
}

- (SEL)selector {
    SEL selector = NULL;

    [self getArgument:&selector atIndex:1];
    return selector;
}

- (void)setSelector:(SEL)selector {
    [self setArgument:&selector atIndex:1];
}

- (void)getArgument:(void *)buffer atIndex:(NSInteger)index {
    if (index < 0 || (NSUInteger)index >= [_signature numberOfArguments]) {
        [NSException raise:NSInvalidArgumentException
                    format:@"argument index %ld out of range", (long)index];
        return;
    }
    memcpy(buffer, (char *)_frame + [_signature _offsetOfArgumentAtIndex:(NSUInteger)index],
           [_signature _sizeOfArgumentAtIndex:(NSUInteger)index]);
}

- (void)setArgument:(void *)buffer atIndex:(NSInteger)index {
    if (index < 0 || (NSUInteger)index >= [_signature numberOfArguments]) {
        [NSException raise:NSInvalidArgumentException
                    format:@"argument index %ld out of range", (long)index];
        return;
    }

    NSUInteger offset = [_signature _offsetOfArgumentAtIndex:(NSUInteger)index];
    NSUInteger size = [_signature _sizeOfArgumentAtIndex:(NSUInteger)index];

    if (_argumentsRetained && *[_signature getArgumentTypeAtIndex:(NSUInteger)index] == '@') {
        id existing = nil;
        id replacement = nil;

        memcpy(&existing, (char *)_frame + offset, sizeof(id));
        memcpy(&replacement, buffer, sizeof(id));
        [replacement retain];
        [existing release];
    }
    memcpy((char *)_frame + offset, buffer, size);
}

- (void)getReturnValue:(void *)buffer {
    NSUInteger length = [_signature methodReturnLength];

    if (length > 0) {
        memcpy(buffer, _returnValue, length);
    }
}

- (void)setReturnValue:(void *)buffer {
    NSUInteger length = [_signature methodReturnLength];

    if (length > 0) {
        memcpy(_returnValue, buffer, length);
    }
}

- (void)retainArguments {
    if (_argumentsRetained) {
        return;
    }
    _argumentsRetained = YES;

    NSUInteger count = [_signature numberOfArguments];

    for (NSUInteger i = 0; i < count; i++) {
        const char *type = [_signature getArgumentTypeAtIndex:i];

        if (*type == '@') {
            id object = nil;

            [self getArgument:&object atIndex:(NSInteger)i];
            [object retain];
        }
    }
}

- (BOOL)argumentsRetained {
    return _argumentsRetained;
}

- (void)invoke {
    id target = [self target];
    SEL selector = [self selector];

    if (target == nil) {
        /* Messaging nil yields a zeroed return, same as a direct send. */
        NSUInteger length = [_signature methodReturnLength];

        if (length > 0) {
            memset(_returnValue, 0, length);
        }
        return;
    }

    IMP implementation;

#if defined(__x86_64__) && !ARGON_LIBOBJC2
    /* a missing method is forwarded by another entry point when the result goes in memory */
    char registers[5];
    size_t part;
    const char *returns = _skipQualifiers([_signature methodReturnType]);

    __NSRegistersOfType(returns, registers, &part);
    if ((*returns == '{' || *returns == '(') && registers[0] == '\0' && !_isOnlyLongDouble(returns))
        implementation = class_getMethodImplementation_stret(object_getClass(target), selector);
    else
#endif
        implementation = class_getMethodImplementation(object_getClass(target), selector);

    if (implementation == NULL) {
        [NSException raise:NSInvalidArgumentException
                    format:@"no implementation for %s", sel_getName(selector)];
        return;
    }

    NSUInteger count = [_signature numberOfArguments], length = [_signature methodReturnLength];
    ffi_type **argumentTypes = calloc(count + 1, sizeof(ffi_type *));
    void **argumentValues = calloc(count + 1, sizeof(void *));
    ffi_type *returnType = NULL;

    /* the method may throw through here */
    @try {
        for (NSUInteger i = 0; i < count; i++) {
            argumentTypes[i] = _ffiTypeForEncoding([_signature getArgumentTypeAtIndex:i]);
            argumentValues[i] = (char *)_frame + [_signature _offsetOfArgumentAtIndex:i];
        }
        /* libffi takes a struct of one long double from the wrong registers */
        returnType = _isOnlyLongDouble([_signature methodReturnType]) ? &ffi_type_longdouble : _ffiTypeForEncoding([_signature methodReturnType]);

        ffi_cif cif;

        if (ffi_prep_cif(&cif, FFI_DEFAULT_ABI, (unsigned)count, returnType, argumentTypes) != FFI_OK)
            [NSException raise:NSInvalidArgumentException
                        format:@"%s has a type that cannot be passed: %s", sel_getName(selector), [_signature _types]];

        /* libffi writes at least a full register for small returns. */
        __attribute__((aligned(16))) char scratch[64];
        void *destination = length >= sizeof(scratch) ? _returnValue : (void *)scratch;

        ffi_call(&cif, FFI_FN(implementation), destination, argumentValues);
        if (length > 0 && destination == (void *)scratch)
            memcpy(_returnValue, scratch, length);
    } @finally {
        for (NSUInteger i = 0; i < count; i++)
            _freeFFIType(argumentTypes[i]);
        _freeFFIType(returnType);
        free(argumentTypes);
        free(argumentValues);
    }
}

- (void)invokeWithTarget:(id)target {
    [self setTarget:target];
    [self invoke];
}

@end

@implementation NSObject (NSMethodSignatureLookup)

+ (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    Method method = class_getClassMethod(self, selector);

    if (method == NULL) {
        return nil;
    }
    return [NSMethodSignature signatureWithObjCTypes:method_getTypeEncoding(method)];
}

- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    Method method = class_getInstanceMethod(object_getClass(self), selector);

    if (method == NULL) {
        return nil;
    }
    return [NSMethodSignature signatureWithObjCTypes:method_getTypeEncoding(method)];
}

+ (NSMethodSignature *)instanceMethodSignatureForSelector:(SEL)selector {
    Method method = class_getInstanceMethod(self, selector);

    if (method == NULL) {
        return nil;
    }
    return [NSMethodSignature signatureWithObjCTypes:method_getTypeEncoding(method)];
}

@end

@implementation NSObject (NSClassName)

- (NSString *)className {
    return NSStringFromClass([self class]);
}

@end
