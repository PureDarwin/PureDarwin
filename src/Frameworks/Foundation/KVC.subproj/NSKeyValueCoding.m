#import <CoreFoundation/CFSet.h>
#import <CoreFoundation/CFArray.h>
#import <Foundation/NSSet.h>
/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSKeyValueCoding.h>
#include <CoreFoundation/CFObjCMessage.h>
#import <Foundation/NSKeyValueObserving.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSIndexSet.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSInvocation.h>
#include <stdlib.h>
#import <Foundation/NSException.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#import <Foundation/NSNull.h>

NSString *const NSUndefinedKeyException = @"NSUndefinedKeyException";

/* Getter lookup order matches Apple's: -getKey, -key, -isKey, then the _key
 * and key instance variables. Only object-typed and the common scalar returns
 * are handled; a scalar comes back boxed in NSNumber/NSValue. */

static SEL selectorForGetter(id self, NSString *key) {
    const char *name = [key UTF8String];
    size_t length = strlen(name);
    char buffer[256];

    if (length == 0 || length + 8 >= sizeof(buffer)) {
        return NULL;
    }

    snprintf(buffer, sizeof(buffer), "get%c%s", toupper(name[0]), name + 1);
    if ([self respondsToSelector:sel_getUid(buffer)]) {
        return sel_getUid(buffer);
    }
    if ([self respondsToSelector:sel_getUid(name)]) {
        return sel_getUid(name);
    }
    snprintf(buffer, sizeof(buffer), "is%c%s", toupper(name[0]), name + 1);
    if ([self respondsToSelector:sel_getUid(buffer)]) {
        return sel_getUid(buffer);
    }
    snprintf(buffer, sizeof(buffer), "_%s", name);
    if ([self respondsToSelector:sel_getUid(buffer)]) {
        return sel_getUid(buffer);
    }
    snprintf(buffer, sizeof(buffer), "_get%c%s", toupper(name[0]), name + 1);
    if ([self respondsToSelector:sel_getUid(buffer)]) {
        return sel_getUid(buffer);
    }
    snprintf(buffer, sizeof(buffer), "_is%c%s", toupper(name[0]), name + 1);
    if ([self respondsToSelector:sel_getUid(buffer)]) {
        return sel_getUid(buffer);
    }
    return NULL;
}

static Ivar ivarForKey(id self, NSString *key) {
    const char *name = [key UTF8String];
    char buffer[256];
    Ivar ivar;

    if (name == NULL || name[0] == 0 || strlen(name) + 8 >= sizeof(buffer))
        return NULL;
    snprintf(buffer, sizeof(buffer), "_%s", name);
    if ((ivar = class_getInstanceVariable([self class], buffer)) != NULL)
        return ivar;
    snprintf(buffer, sizeof(buffer), "_is%c%s", toupper(name[0]), name + 1);
    if ((ivar = class_getInstanceVariable([self class], buffer)) != NULL)
        return ivar;
    if ((ivar = class_getInstanceVariable([self class], name)) != NULL)
        return ivar;
    snprintf(buffer, sizeof(buffer), "is%c%s", toupper(name[0]), name + 1);
    return class_getInstanceVariable([self class], buffer);
}

/* Boxes whatever the getter returns, based on its encoded return type. */
static id boxedReturnValue(id self, SEL selector) {
    Method method = class_getInstanceMethod([self class], selector);
    char type[64];

    if (method == NULL) {
        return nil;
    }
    method_getReturnType(method, type, sizeof(type));

    switch (type[0]) {
        case '@':
        case '#':
            return CF_MSGSEND(id (*)(id, SEL), self, selector);
        case 'c':
            return [NSNumber numberWithChar:CF_MSGSEND(char (*)(id, SEL), self, selector)];
        case 'i':
            return [NSNumber numberWithInt:CF_MSGSEND(int (*)(id, SEL), self, selector)];
        case 's':
            return [NSNumber numberWithShort:CF_MSGSEND(short (*)(id, SEL), self, selector)];
        case 'l':
        case 'q':
            return [NSNumber numberWithLongLong:CF_MSGSEND(long long (*)(id, SEL), self, selector)];
        case 'C':
            return [NSNumber numberWithUnsignedChar:CF_MSGSEND(unsigned char (*)(id, SEL), self, selector)];
        case 'I':
            return [NSNumber numberWithUnsignedInt:CF_MSGSEND(unsigned (*)(id, SEL), self, selector)];
        case 'S':
            return [NSNumber numberWithUnsignedShort:CF_MSGSEND(unsigned short (*)(id, SEL), self, selector)];
        case 'L':
        case 'Q':
            return [NSNumber numberWithUnsignedLongLong:CF_MSGSEND(unsigned long long (*)(id, SEL), self, selector)];
        case 'f':
            return [NSNumber numberWithFloat:CF_MSGSEND(float (*)(id, SEL), self, selector)];
        case 'd':
            return [NSNumber numberWithDouble:CF_MSGSEND(double (*)(id, SEL), self, selector)];
        case 'B':
            return [NSNumber numberWithBool:CF_MSGSEND(BOOL (*)(id, SEL), self, selector)];
        case '{': {
            // structs such as CGPoint and CGRect come back in an NSValue of their own type
            NSMethodSignature *signature = [self methodSignatureForSelector:selector];
            NSUInteger length = [signature methodReturnLength];
            NSInvocation *invocation;
            NSValue *value;
            void *bytes;

            if (signature == nil || length == 0 || (bytes = calloc(1, length)) == NULL)
                return nil;
            invocation = [NSInvocation invocationWithMethodSignature:signature];
            [invocation setTarget:self];
            [invocation setSelector:selector];
            [invocation invoke];
            [invocation getReturnValue:bytes];
            value = [NSValue valueWithBytes:bytes objCType:[signature methodReturnType]];
            free(bytes);
            return value;
        }
        default:
            return nil;
    }
}

// scalar and struct setters take the unboxed value, the way the getter boxed it
// returns NO for object setters, which take the value as it is
// a number or structure taken out of its object, NO for a type key-value coding has no object for
static BOOL unboxValue(id value, const char *type, void *bytes) {
    switch (type[0]) {
        case 'c': *(char *)bytes = [value charValue]; return YES;
        case 'C': *(unsigned char *)bytes = [value unsignedCharValue]; return YES;
        case 's': *(short *)bytes = [value shortValue]; return YES;
        case 'S': *(unsigned short *)bytes = [value unsignedShortValue]; return YES;
        case 'i': *(int *)bytes = [value intValue]; return YES;
        case 'I': *(unsigned *)bytes = [value unsignedIntValue]; return YES;
        case 'l': *(long *)bytes = [value longValue]; return YES;
        case 'L': *(unsigned long *)bytes = [value unsignedLongValue]; return YES;
        case 'q': *(long long *)bytes = [value longLongValue]; return YES;
        case 'Q': *(unsigned long long *)bytes = [value unsignedLongLongValue]; return YES;
        case 'f': *(float *)bytes = [value floatValue]; return YES;
        case 'd': *(double *)bytes = [value doubleValue]; return YES;
        case 'B': *(BOOL *)bytes = [value boolValue]; return YES;
        case '{': [value getValue:bytes]; return YES;
    }
    return NO;
}

// the other way round, for an instance variable without a method
static id boxValue(const char *type, const void *bytes) {
    switch (type[0]) {
        case 'c': return [NSNumber numberWithChar:*(const char *)bytes];
        case 'C': return [NSNumber numberWithUnsignedChar:*(const unsigned char *)bytes];
        case 's': return [NSNumber numberWithShort:*(const short *)bytes];
        case 'S': return [NSNumber numberWithUnsignedShort:*(const unsigned short *)bytes];
        case 'i': return [NSNumber numberWithInt:*(const int *)bytes];
        case 'I': return [NSNumber numberWithUnsignedInt:*(const unsigned *)bytes];
        case 'l': return [NSNumber numberWithLong:*(const long *)bytes];
        case 'L': return [NSNumber numberWithUnsignedLong:*(const unsigned long *)bytes];
        case 'q': return [NSNumber numberWithLongLong:*(const long long *)bytes];
        case 'Q': return [NSNumber numberWithUnsignedLongLong:*(const unsigned long long *)bytes];
        case 'f': return [NSNumber numberWithFloat:*(const float *)bytes];
        case 'd': return [NSNumber numberWithDouble:*(const double *)bytes];
        case 'B': return [NSNumber numberWithBool:*(const BOOL *)bytes];
        case '{': return [NSValue valueWithBytes:bytes objCType:type];
    }
    return nil;
}

static BOOL setThroughSetter(id self, SEL setter, id value, NSString *key) {
    NSMethodSignature *signature = [self methodSignatureForSelector:setter];
    const char *type;
    NSUInteger size = 0, alignment = 0;
    NSInvocation *invocation;
    void *bytes;

    if (signature == nil || [signature numberOfArguments] != 3)
        return NO;
    type = [signature getArgumentTypeAtIndex:2];
    while (*type == 'r' || *type == 'n' || *type == 'N' || *type == 'o' || *type == 'O' || *type == 'R' || *type == 'V')
        type++;
    if (type[0] == '@' || type[0] == '#')
        return NO;
    if (value == nil) {
        [self setNilValueForKey:key];
        return YES;
    }
    NSGetSizeAndAlignment(type, &size, &alignment);
    if (size == 0 || (bytes = calloc(1, size)) == NULL)
        return NO;
    if (!unboxValue(value, type, bytes)) {
        free(bytes);
        return NO;
    }
    invocation = [NSInvocation invocationWithMethodSignature:signature];
    [invocation setTarget:self];
    [invocation setSelector:setter];
    [invocation setArgument:bytes atIndex:2];
    [invocation invoke];
    free(bytes);
    return YES;
}

extern Boolean _CFSetIsMutable(CFSetRef);
extern Boolean _CFArrayIsMutable(CFArrayRef);
extern int _CFIsObjC(CFTypeID typeID, void *obj);

static BOOL _pdSetIsActuallyMutable(id val) {
    if (!val || ![val isKindOfClass:[NSMutableSet class]]) return NO;
    if (_CFIsObjC(CFSetGetTypeID(), val)) return YES;
    return _CFSetIsMutable((CFSetRef)val) ? YES : NO;
}

static BOOL _pdArrayIsActuallyMutable(id val) {
    if (!val || ![val isKindOfClass:[NSMutableArray class]]) return NO;
    if (_CFIsObjC(CFArrayGetTypeID(), val)) return YES;
    return _CFArrayIsMutable((CFArrayRef)val) ? YES : NO;
}

@interface _PDKVMutableSetProxy : NSMutableSet {
    id _target;
    NSString *_key;
    SEL _addObjSel;
    SEL _remObjSel;
    SEL _addSetSel;
    SEL _remSetSel;
}
- (instancetype)initWithTarget:(id)target key:(NSString *)key;
@end

// a void method taking one object, sent through its IMP: libobjc2 has no objc_msgSend for WebAssembly
static inline void PDKVCSend(id target, SEL sel, id object)
{
    ((void (*)(id, SEL, id))[target methodForSelector:sel])(target, sel, object);
}

@implementation _PDKVMutableSetProxy
- (instancetype)initWithTarget:(id)target key:(NSString *)key {
    self = [super init];
    if (self) {
        _target = [target retain];
        _key = [key copy];
        if ([key length] > 0) {
            NSString *cap = [[[key substringToIndex:1] uppercaseString] stringByAppendingString:[key substringFromIndex:1]];
            SEL s;
            s = NSSelectorFromString([NSString stringWithFormat:@"add%@Object:", cap]);
            if ([target respondsToSelector:s]) _addObjSel = s;
            s = NSSelectorFromString([NSString stringWithFormat:@"remove%@Object:", cap]);
            if ([target respondsToSelector:s]) _remObjSel = s;
            s = NSSelectorFromString([NSString stringWithFormat:@"add%@:", cap]);
            if ([target respondsToSelector:s]) _addSetSel = s;
            s = NSSelectorFromString([NSString stringWithFormat:@"remove%@:", cap]);
            if ([target respondsToSelector:s]) _remSetSel = s;
        }
    }
    return self;
}
- (void)dealloc {
    [_target release];
    [_key release];
    [super dealloc];
}
- (NSSet *)_currentSet {
    id val = [_target valueForKey:_key];
    return [val isKindOfClass:[NSSet class]] ? val : [NSSet set];
}
- (NSUInteger)count { return [[self _currentSet] count]; }
- (id)member:(id)object { return [[self _currentSet] member:object]; }
- (NSEnumerator *)objectEnumerator { return [[self _currentSet] objectEnumerator]; }
- (void)_mutateWithBlock:(void (^)(NSMutableSet *s))block {
    id cur = [_target valueForKey:_key];
    if (_pdSetIsActuallyMutable(cur)) {
        [_target willChangeValueForKey:_key];
        block((NSMutableSet *)cur);
        [_target didChangeValueForKey:_key];
    } else {
        NSMutableSet *copy = [cur isKindOfClass:[NSSet class]] ? [NSMutableSet setWithSet:cur] : [NSMutableSet set];
        block(copy);
        [_target setValue:copy forKey:_key];
    }
}
- (void)addObject:(id)object {
    if (!object) return;
    if (_addObjSel) { PDKVCSend(_target, _addObjSel, object); return; }
    if (_addSetSel) { PDKVCSend(_target, _addSetSel, [NSSet setWithObject:object]); return; }
    [self _mutateWithBlock:^(NSMutableSet *s) { [s addObject:object]; }];
}
- (void)removeObject:(id)object {
    if (!object) return;
    if (_remObjSel) { PDKVCSend(_target, _remObjSel, object); return; }
    if (_remSetSel) { PDKVCSend(_target, _remSetSel, [NSSet setWithObject:object]); return; }
    [self _mutateWithBlock:^(NSMutableSet *s) { [s removeObject:object]; }];
}
- (void)unionSet:(NSSet *)other {
    if (_addSetSel) { PDKVCSend(_target, _addSetSel, other); return; }
    [self _mutateWithBlock:^(NSMutableSet *s) { [s unionSet:other]; }];
}
- (void)minusSet:(NSSet *)other {
    if (_remSetSel) { PDKVCSend(_target, _remSetSel, other); return; }
    [self _mutateWithBlock:^(NSMutableSet *s) { [s minusSet:other]; }];
}
- (void)removeAllObjects {
    if (_remSetSel) { PDKVCSend(_target, _remSetSel, [NSSet setWithSet:[self _currentSet]]); return; }
    [self _mutateWithBlock:^(NSMutableSet *s) { [s removeAllObjects]; }];
}
- (void)setSet:(NSSet *)other {
    [self _mutateWithBlock:^(NSMutableSet *s) { [s setSet:other]; }];
}
@end

@interface _PDKVMutableArrayProxy : NSMutableArray {
    id _target;
    NSString *_key;
    // the target's own indexed accessors, used when it has one to insert and one to remove
    SEL _insertSel, _insertManySel, _removeSel, _removeManySel, _replaceSel, _replaceManySel;
}
- (instancetype)initWithTarget:(id)target key:(NSString *)key;
@end

@implementation _PDKVMutableArrayProxy
- (instancetype)initWithTarget:(id)target key:(NSString *)key {
    self = [super init];
    if (self) {
        _target = [target retain];
        _key = [key copy];
        if ([key length] > 0) {
            NSString *cap = [[[key substringToIndex:1] uppercaseString] stringByAppendingString:[key substringFromIndex:1]];

            _insertSel = [self _accessor:[NSString stringWithFormat:@"insertObject:in%@AtIndex:", cap]];
            _insertManySel = [self _accessor:[NSString stringWithFormat:@"insert%@:atIndexes:", cap]];
            _removeSel = [self _accessor:[NSString stringWithFormat:@"removeObjectFrom%@AtIndex:", cap]];
            _removeManySel = [self _accessor:[NSString stringWithFormat:@"remove%@AtIndexes:", cap]];
            _replaceSel = [self _accessor:[NSString stringWithFormat:@"replaceObjectIn%@AtIndex:withObject:", cap]];
            _replaceManySel = [self _accessor:[NSString stringWithFormat:@"replace%@AtIndexes:with%@:", cap, cap]];
        }
    }
    return self;
}
- (void)dealloc {
    [_target release];
    [_key release];
    [super dealloc];
}
- (NSArray *)_currentArray {
    id val = [_target valueForKey:_key];
    return [val isKindOfClass:[NSArray class]] ? val : [NSArray array];
}
- (NSUInteger)count { return [[self _currentArray] count]; }
- (id)objectAtIndex:(NSUInteger)index { return [[self _currentArray] objectAtIndex:index]; }
- (void)_mutateWithBlock:(void (^)(NSMutableArray *a))block {
    id cur = [_target valueForKey:_key];
    if (_pdArrayIsActuallyMutable(cur)) {
        [_target willChangeValueForKey:_key];
        block((NSMutableArray *)cur);
        [_target didChangeValueForKey:_key];
    } else {
        NSMutableArray *copy = [cur isKindOfClass:[NSArray class]] ? [NSMutableArray arrayWithArray:cur] : [NSMutableArray array];
        block(copy);
        [_target setValue:copy forKey:_key];
    }
}
- (SEL)_accessor:(NSString *)name {
    SEL selector = NSSelectorFromString(name);

    return [_target respondsToSelector:selector] ? selector : NULL;
}
- (BOOL)_usesAccessors {
    return (_insertSel || _insertManySel) && (_removeSel || _removeManySel);
}
// each sent through its IMP, with the parameter types the accessors are documented with
- (void)_send:(SEL)selector index:(NSUInteger)index {
    ((void (*)(id, SEL, NSUInteger))[_target methodForSelector:selector])(_target, selector, index);
}
- (void)_send:(SEL)selector object:(id)first object:(id)second {
    ((void (*)(id, SEL, id, id))[_target methodForSelector:selector])(_target, selector, first, second);
}
- (void)addObject:(id)anObject {
    if ([self _usesAccessors]) { [self insertObject:anObject atIndex:[self count]]; return; }
    [self _mutateWithBlock:^(NSMutableArray *a) { [a addObject:anObject]; }];
}
- (void)insertObject:(id)anObject atIndex:(NSUInteger)index {
    if ([self _usesAccessors]) {
        if (_insertSel)
            ((void (*)(id, SEL, id, NSUInteger))[_target methodForSelector:_insertSel])(_target, _insertSel, anObject, index);
        else
            [self _send:_insertManySel object:[NSArray arrayWithObject:anObject] object:[NSIndexSet indexSetWithIndex:index]];
        return;
    }
    [self _mutateWithBlock:^(NSMutableArray *a) { [a insertObject:anObject atIndex:index]; }];
}
- (void)removeLastObject {
    if ([self _usesAccessors]) {
        NSUInteger count = [self count];

        if (count > 0)
            [self removeObjectAtIndex:count - 1];
        return;
    }
    [self _mutateWithBlock:^(NSMutableArray *a) { [a removeLastObject]; }];
}
- (void)removeObjectAtIndex:(NSUInteger)index {
    if ([self _usesAccessors]) {
        if (_removeSel)
            [self _send:_removeSel index:index];
        else
            PDKVCSend(_target, _removeManySel, [NSIndexSet indexSetWithIndex:index]);
        return;
    }
    [self _mutateWithBlock:^(NSMutableArray *a) { [a removeObjectAtIndex:index]; }];
}
- (void)replaceObjectAtIndex:(NSUInteger)index withObject:(id)anObject {
    if ([self _usesAccessors]) {
        if (_replaceSel) {
            ((void (*)(id, SEL, NSUInteger, id))[_target methodForSelector:_replaceSel])(_target, _replaceSel, index, anObject);
        } else if (_replaceManySel) {
            [self _send:_replaceManySel object:[NSIndexSet indexSetWithIndex:index] object:[NSArray arrayWithObject:anObject]];
        } else {
            [self removeObjectAtIndex:index];
            [self insertObject:anObject atIndex:index];
        }
        return;
    }
    [self _mutateWithBlock:^(NSMutableArray *a) { [a replaceObjectAtIndex:index withObject:anObject]; }];
}
- (void)removeAllObjects {
    if ([self _usesAccessors]) {
        NSUInteger count = [self count];

        if (_removeManySel && count > 0)
            PDKVCSend(_target, _removeManySel, [NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0, count)]);
        else
            while (count > 0)
                [self removeObjectAtIndex:--count];
        return;
    }
    [self _mutateWithBlock:^(NSMutableArray *a) { [a removeAllObjects]; }];
}
@end


@interface _PDKVArrayProxy : NSArray {
    id _target;
    SEL _countSel;
    SEL _objectAtIndexSel;
    SEL _objectsAtIndexesSel;
}
- (instancetype)initWithTarget:(id)target countSel:(SEL)countSel objectAtIndexSel:(SEL)objSel objectsAtIndexesSel:(SEL)objsSel;
@end

@implementation _PDKVArrayProxy

- (instancetype)initWithTarget:(id)target countSel:(SEL)countSel objectAtIndexSel:(SEL)objSel objectsAtIndexesSel:(SEL)objsSel {
    self = [super init];
    if (self != nil) {
        _target = [target retain];
        _countSel = countSel;
        _objectAtIndexSel = objSel;
        _objectsAtIndexesSel = objsSel;
    }
    return self;
}

- (void)dealloc {
    [_target release];
    [super dealloc];
}

- (NSUInteger)count {
    return CF_MSGSEND(NSUInteger (*)(id, SEL), _target, _countSel);
}

- (id)objectAtIndex:(NSUInteger)index {
    if (_objectAtIndexSel != NULL) {
        return CF_MSGSEND(id (*)(id, SEL, NSUInteger), _target, _objectAtIndexSel, index);
    }
    NSIndexSet *set = [NSIndexSet indexSetWithIndex:index];
    NSArray *arr = CF_MSGSEND(id (*)(id, SEL, id), _target, _objectsAtIndexesSel, set);
    return [arr objectAtIndex:0];
}

@end

@interface _PDKVSetProxy : NSSet {
    id _target;
    SEL _countSel;
    SEL _enumeratorSel;
    SEL _memberSel;
}
- (instancetype)initWithTarget:(id)target countSel:(SEL)countSel enumeratorSel:(SEL)enumSel memberSel:(SEL)memSel;
@end

@implementation _PDKVSetProxy

- (instancetype)initWithTarget:(id)target countSel:(SEL)countSel enumeratorSel:(SEL)enumSel memberSel:(SEL)memSel {
    self = [super init];
    if (self != nil) {
        _target = [target retain];
        _countSel = countSel;
        _enumeratorSel = enumSel;
        _memberSel = memSel;
    }
    return self;
}

- (void)dealloc {
    [_target release];
    [super dealloc];
}

- (NSUInteger)count {
    return CF_MSGSEND(NSUInteger (*)(id, SEL), _target, _countSel);
}

- (id)member:(id)object {
    return CF_MSGSEND(id (*)(id, SEL, id), _target, _memberSel, object);
}

- (NSEnumerator *)objectEnumerator {
    return CF_MSGSEND(id (*)(id, SEL), _target, _enumeratorSel);
}

@end

@implementation NSObject (NSKeyValueCoding)

+ (BOOL)accessInstanceVariablesDirectly {
    return YES;
}

- (id)valueForKey:(NSString *)key {
    SEL getter = selectorForGetter(self, key);

    if (getter != NULL) {
        return boxedReturnValue(self, getter);
    }

    const char *kname = [key UTF8String];
    if (kname != NULL && kname[0] != 0) {
        char cap = (char)toupper((unsigned char)kname[0]);
        const char *rest = kname + 1;
        char buf[256];

        snprintf(buf, sizeof(buf), "countOf%c%s", cap, rest);
        SEL countSel = sel_getUid(buf);
        if ([self respondsToSelector:countSel]) {
            snprintf(buf, sizeof(buf), "objectIn%c%sAtIndex:", cap, rest);
            SEL objAtIdx = sel_getUid(buf);
            BOOL hasObj = [self respondsToSelector:objAtIdx];

            snprintf(buf, sizeof(buf), "%sAtIndexes:", kname);
            SEL objsAtIdxs = sel_getUid(buf);
            BOOL hasObjs = [self respondsToSelector:objsAtIdxs];

            if (hasObj || hasObjs) {
                return [[[_PDKVArrayProxy alloc] initWithTarget:self
                                                       countSel:countSel
                                               objectAtIndexSel:hasObj ? objAtIdx : NULL
                                            objectsAtIndexesSel:hasObjs ? objsAtIdxs : NULL] autorelease];
            }

            snprintf(buf, sizeof(buf), "enumeratorOf%c%s", cap, rest);
            SEL enumSel = sel_getUid(buf);
            snprintf(buf, sizeof(buf), "memberOf%c%s:", cap, rest);
            SEL memSel = sel_getUid(buf);
            if ([self respondsToSelector:enumSel] && [self respondsToSelector:memSel]) {
                return [[[_PDKVSetProxy alloc] initWithTarget:self
                                                     countSel:countSel
                                                enumeratorSel:enumSel
                                                    memberSel:memSel] autorelease];
            }
        }
    }

    if ([[self class] accessInstanceVariablesDirectly]) {
        Ivar ivar = ivarForKey(self, key);

        if (ivar != NULL) {
            const char *type = ivar_getTypeEncoding(ivar);

            if (type != NULL && (type[0] == '@' || type[0] == '#')) {
                return object_getIvar(self, ivar);
            }
            id boxed = type != NULL ? boxValue(type, (const char *)self + ivar_getOffset(ivar)) : nil;
            if (boxed != nil)
                return boxed;
        }
    }
    return [self valueForUndefinedKey:key];
}

- (void)setValue:(id)value forKey:(NSString *)key {
    const char *name = [key UTF8String];

    /* No isa-swizzling here, so this is where automatic KVO notification
     * happens: anything routed through KVC notifies its observers. */
    BOOL notifies = [[self class] automaticallyNotifiesObserversForKey:key];
    if (notifies) {
        [self willChangeValueForKey:key];
    }
    char buffer[256];

    snprintf(buffer, sizeof(buffer), "set%c%s:", toupper(name[0]), name + 1);
    SEL setter = sel_getUid(buffer);
    if (![self respondsToSelector:setter]) {
        snprintf(buffer, sizeof(buffer), "_set%c%s:", toupper(name[0]), name + 1);
        setter = sel_getUid(buffer);
    }

    if ([self respondsToSelector:setter]) {
        if (!setThroughSetter(self, setter, value, key))
            CF_MSGSEND(void (*)(id, SEL, id), self, setter, value);
        if (notifies) {
            [self didChangeValueForKey:key];
        }
        return;
    }

    if ([[self class] accessInstanceVariablesDirectly]) {
        Ivar ivar = ivarForKey(self, key);

        if (ivar != NULL) {
            const char *type = ivar_getTypeEncoding(ivar);

            if (type != NULL && (type[0] == '@' || type[0] == '#')) {
                id existing = object_getIvar(self, ivar);

                if (existing != value) {
                    [value retain];
                    [existing release];
                    object_setIvar(self, ivar, value);
                }
                if (notifies) {
                    [self didChangeValueForKey:key];
                }
                return;
            }
            // nil for a number or structure goes to -setNilValueForKey:
            NSUInteger size = 0;
            if (type != NULL && strchr("cCsSiIlLqQfdB{", type[0]) != NULL)
                NSGetSizeAndAlignment(type, &size, NULL);
            if (size != 0) {
                char bytes[size];

                if (value == nil)
                    [self setNilValueForKey:key];
                else if (unboxValue(value, type, bytes))
                    memcpy((char *)self + ivar_getOffset(ivar), bytes, size);
                if (notifies)
                    [self didChangeValueForKey:key];
                return;
            }
        }
    }
    if (notifies) {
        [self didChangeValueForKey:key];
    }
    [self setValue:value forUndefinedKey:key];
}

- (id)valueForKeyPath:(NSString *)keyPath {
    NSArray *components = [keyPath componentsSeparatedByString:@"."];
    NSUInteger count = [components count];
    id current = self;

    for (NSUInteger i = 0; i < count && current != nil; i++) {
        current = [current valueForKey:[components objectAtIndex:i]];
    }
    return current;
}

- (void)setValue:(id)value forKeyPath:(NSString *)keyPath {
    NSArray *components = [keyPath componentsSeparatedByString:@"."];
    NSUInteger count = [components count];
    id current = self;

    for (NSUInteger i = 0; i + 1 < count && current != nil; i++) {
        current = [current valueForKey:[components objectAtIndex:i]];
    }
    [current setValue:value forKey:[components lastObject]];
}

- (id)valueForUndefinedKey:(NSString *)key {
    [NSException raise:NSUndefinedKeyException
                format:@"[%@ valueForKey:] this class is not key value coding-compliant for the key %@",
                       NSStringFromClass([self class]), key];
    return nil;
}

- (void)setValue:(id)value forUndefinedKey:(NSString *)key {
    [NSException raise:NSUndefinedKeyException
                format:@"[%@ setValue:forKey:] this class is not key value coding-compliant for the key %@",
                       NSStringFromClass([self class]), key];
}

- (void)setNilValueForKey:(NSString *)key {
    [NSException raise:NSInvalidArgumentException
                format:@"[%@ setNilValueForKey:] cannot set nil for key %@",
                       NSStringFromClass([self class]), key];
}

- (NSDictionary *)dictionaryWithValuesForKeys:(NSArray *)keys {
    NSMutableDictionary *result = [NSMutableDictionary dictionary];
    NSUInteger count = [keys count];

    for (NSUInteger i = 0; i < count; i++) {
        NSString *key = [keys objectAtIndex:i];
        id value = [self valueForKey:key];

        [result setObject:(value != nil) ? value : (id)[NSNull null] forKey:key];
    }
    return result;
}

- (BOOL)validateValue:(id *)value forKey:(NSString *)key error:(NSError **)error {
    if ([key length] > 0) {
        NSString *name = [NSString stringWithFormat:@"validate%@%@:error:", [[key substringToIndex:1] uppercaseString], [key substringFromIndex:1]];
        SEL selector = NSSelectorFromString(name);

        if ([self respondsToSelector:selector])
            return ((BOOL (*)(id, SEL, id *, NSError **))objc_msgSend)(self, selector, value, error);
    }
    return YES;
}

- (BOOL)validateValue:(id *)value forKeyPath:(NSString *)keyPath error:(NSError **)error {
    NSRange dot = [keyPath rangeOfString:@"."];

    if (dot.location == NSNotFound)
        return [self validateValue:value forKey:keyPath error:error];
    return [[self valueForKey:[keyPath substringToIndex:dot.location]] validateValue:value forKeyPath:[keyPath substringFromIndex:NSMaxRange(dot)] error:error];
}

- (void)setValuesForKeysWithDictionary:(NSDictionary *)values {
    NSArray *keys = [values allKeys];
    NSUInteger count = [keys count];

    for (NSUInteger i = 0; i < count; i++) {
        NSString *key = [keys objectAtIndex:i];

        [self setValue:[values objectForKey:key] forKey:key];
    }
}

- (NSMutableSet *)mutableSetValueForKey:(NSString *)key {
    return [[[_PDKVMutableSetProxy alloc] initWithTarget:self key:key] autorelease];
}

- (NSMutableArray *)mutableArrayValueForKey:(NSString *)key {
    return [[[_PDKVMutableArrayProxy alloc] initWithTarget:self key:key] autorelease];
}

@end


@interface NSKeyBinding : NSObject {
    Class _class;
    NSString *_key;
    int _typeMask;
}
- (instancetype)initWithClass:(Class)cls key:(NSString *)key typeMask:(int)mask;
- (Class)targetClass;
- (NSString *)key;
- (id)getValueFromObject:(id)object;
- (void)setValue:(id)value inObject:(id)object;
- (BOOL)isScalarProperty;
@end

static SEL _pdStoredGetter(id obj, NSString *key) {
    const char *name = [key UTF8String];
    char buf[256];
    if (name == NULL || name[0] == 0 || strlen(name) + 8 >= sizeof(buf))
        return NULL;
    snprintf(buf, sizeof(buf), "_get%c%s", toupper(name[0]), name + 1);
    if ([obj respondsToSelector:sel_getUid(buf)])
        return sel_getUid(buf);
    snprintf(buf, sizeof(buf), "_%s", name);
    if ([obj respondsToSelector:sel_getUid(buf)])
        return sel_getUid(buf);
    snprintf(buf, sizeof(buf), "_is%c%s", toupper(name[0]), name + 1);
    if ([obj respondsToSelector:sel_getUid(buf)])
        return sel_getUid(buf);
    return NULL;
}

static SEL _pdStoredSetter(id obj, NSString *key) {
    const char *name = [key UTF8String];
    char buf[256];
    if (name == NULL || name[0] == 0 || strlen(name) + 8 >= sizeof(buf))
        return NULL;
    snprintf(buf, sizeof(buf), "_set%c%s:", toupper(name[0]), name + 1);
    if ([obj respondsToSelector:sel_getUid(buf)])
        return sel_getUid(buf);
    return NULL;
}

@implementation NSKeyBinding
- (instancetype)initWithClass:(Class)cls key:(NSString *)key typeMask:(int)mask {
    self = [super init];
    if (self != nil) {
        _class = cls;
        _key = [key copy];
        _typeMask = mask;
    }
    return self;
}
- (void)dealloc {
    [_key release];
    [super dealloc];
}
- (Class)targetClass {
    return _class;
}
- (NSString *)key {
    return _key;
}
- (id)getValueFromObject:(id)object {
    if (_typeMask & 2) {
        SEL sel = _pdStoredGetter(object, _key);
        if (sel != NULL)
            return boxedReturnValue(object, sel);
    }
    return [object valueForKey:_key];
}
- (void)setValue:(id)value inObject:(id)object {
    if (_typeMask & 2) {
        SEL sel = _pdStoredSetter(object, _key);
        if (sel != NULL) {
            if (!setThroughSetter(object, sel, value, _key))
                CF_MSGSEND(void (*)(id, SEL, id), object, sel, value);
            return;
        }
    }
    [object setValue:value forKey:_key];
}
- (BOOL)isScalarProperty {
    if (_class == Nil || _key == nil)
        return NO;
    const char *name = [_key UTF8String];
    if (name == NULL || name[0] == 0)
        return NO;
    char buf[256];
    Method m = NULL;
    if (strlen(name) + 8 < sizeof(buf)) {
        if (_typeMask & 2) {
            snprintf(buf, sizeof(buf), "_get%c%s", toupper(name[0]), name + 1);
            if ((m = class_getInstanceMethod(_class, sel_getUid(buf))) == NULL) {
                snprintf(buf, sizeof(buf), "_%s", name);
                if ((m = class_getInstanceMethod(_class, sel_getUid(buf))) == NULL) {
                    snprintf(buf, sizeof(buf), "_is%c%s", toupper(name[0]), name + 1);
                    m = class_getInstanceMethod(_class, sel_getUid(buf));
                }
            }
        }
        if (m == NULL) {
            snprintf(buf, sizeof(buf), "get%c%s", toupper(name[0]), name + 1);
            if ((m = class_getInstanceMethod(_class, sel_getUid(buf))) == NULL)
                if ((m = class_getInstanceMethod(_class, sel_getUid(name))) == NULL) {
                    snprintf(buf, sizeof(buf), "is%c%s", toupper(name[0]), name + 1);
                    m = class_getInstanceMethod(_class, sel_getUid(buf));
                }
        }
    }
    if (m != NULL) {
        char type[64];
        method_getReturnType(m, type, sizeof(type));
        return (type[0] != '@' && type[0] != '#' && type[0] != 'v');
    }
    return NO;
}
@end

@interface NSKeyGetBinding : NSKeyBinding
@end
@implementation NSKeyGetBinding
@end

@interface NSKeySetBinding : NSKeyBinding
@end
@implementation NSKeySetBinding
@end

@implementation NSObject (NSKeyValueBindingCreationLegacy)
- (id)keyValueBindingForKey:(NSString *)key typeMask:(int)mask {
    Class cls = (mask & 2) ? [NSKeyGetBinding class] : [NSKeySetBinding class];
    return [[[cls alloc] initWithClass:[self class] key:key typeMask:mask] autorelease];
}
@end
