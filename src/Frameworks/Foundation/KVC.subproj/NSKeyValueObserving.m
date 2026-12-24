/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSKeyValueObserving.h>
#include <CoreFoundation/CFObjCMessage.h>
#import <Foundation/NSKeyValueCoding.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSIndexSet.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSLock.h>
#include <dispatch/dispatch.h>
#import <Foundation/NSSet.h>
#import <Foundation/NSObjCRuntime.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <ctype.h>
#include <string.h>
#include <stdio.h>

NSKeyValueChangeKey const NSKeyValueChangeKindKey = @"kind";
NSKeyValueChangeKey const NSKeyValueChangeNewKey = @"new";
NSKeyValueChangeKey const NSKeyValueChangeOldKey = @"old";
NSKeyValueChangeKey const NSKeyValueChangeIndexesKey = @"indexes";
NSKeyValueChangeKey const NSKeyValueChangeNotificationIsPriorKey = @"notificationIsPrior";

/* Explicit KVO: -willChangeValueForKey:/-didChangeValueForKey: notify, and so
 * does -setValue:forKey:. There is no isa-swizzling, so a plain setter called
 * directly does NOT notify - a class that wants automatic notification has to
 * bracket its setter with will/did, which is what Cocotron's AppKit does. */

static id kvoSafeValueForKey(id obj, NSString *key) {
    if (obj == nil || key == nil || [key length] == 0)
        return nil;
    SEL sel = NSSelectorFromString(key);
    if ((sel != NULL && [obj respondsToSelector:sel]) || [obj isKindOfClass:[NSDictionary class]])
        return [obj valueForKey:key];
    return nil;
}

@interface NSKVONestedForwarder : NSObject {
@public
    __unsafe_unretained id _rootObject;
    __unsafe_unretained NSObject *_rootObserver;
    NSString *_rootKeyPath;
    NSKeyValueObservingOptions _rootOptions;
    void *_rootContext;
    __unsafe_unretained id _childObject;
    NSString *_childKeyPath;
    BOOL _active;
}
- (void)attachToChild:(id)child;
- (void)detach;
@end

@implementation NSKVONestedForwarder

- (void)attachToChild:(id)child {
    if (_childObject == child)
        return;
    if (_childObject != nil) {
        id old = _childObject;
        _childObject = nil;
        [old removeObserver:self forKeyPath:_childKeyPath context:self];
    }
    if (child != nil && _active) {
        _childObject = child;
        [child addObserver:self
                forKeyPath:_childKeyPath
                   options:(_rootOptions & ~NSKeyValueObservingOptionInitial)
                   context:self];
    }
}

- (void)detach {
    _active = NO;
    if (_childObject != nil) {
        id old = _childObject;
        _childObject = nil;
        [old removeObserver:self forKeyPath:_childKeyPath context:self];
    }
}

- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context {
    (void)keyPath; (void)object; (void)context;
    if (!_active || _rootObserver == nil || _rootObject == nil)
        return;
    NSMutableDictionary *fwd = [NSMutableDictionary dictionary];
    id kind = [change objectForKey:NSKeyValueChangeKindKey];
    [fwd setObject:(kind != nil ? kind : [NSNumber numberWithUnsignedInteger:NSKeyValueChangeSetting])
            forKey:NSKeyValueChangeKindKey];
    id isPrior = [change objectForKey:NSKeyValueChangeNotificationIsPriorKey];
    if (isPrior != nil) {
        [fwd setObject:isPrior forKey:NSKeyValueChangeNotificationIsPriorKey];
    } else if (_rootOptions & NSKeyValueObservingOptionNew) {
        @try {
            id val = [_rootObject valueForKeyPath:_rootKeyPath];
            if (val != nil)
                [fwd setObject:val forKey:NSKeyValueChangeNewKey];
        } @catch (id ex) {
        }
    }
    if (_rootOptions & NSKeyValueObservingOptionOld) {
        id oldVal = [change objectForKey:NSKeyValueChangeOldKey];
        if (oldVal != nil)
            [fwd setObject:oldVal forKey:NSKeyValueChangeOldKey];
    }
    [_rootObserver observeValueForKeyPath:_rootKeyPath
                                 ofObject:_rootObject
                                   change:fwd
                                  context:_rootContext];
}

- (void)dealloc {
    [self detach];
    [_rootKeyPath release];
    [_childKeyPath release];
    [super dealloc];
}

@end

@interface NSKVOObservation : NSObject {
@public
    __unsafe_unretained NSObject *_observer;
    NSString *_keyPath;
    NSString *_headKey;
    NSString *_tailPath;
    NSKeyValueObservingOptions _options;
    void *_context;
    id _priorValue;
    NSKVONestedForwarder *_nestedForwarder;
    NSMutableArray *_depForwarders;
}
- (void)detachForwarders;
@end

@implementation NSKVOObservation

- (void)detachForwarders {
    [_nestedForwarder detach];
    for (NSKVONestedForwarder *fwd in _depForwarders) {
        [fwd detach];
    }
}

- (void)dealloc {
    [self detachForwarders];
    [_nestedForwarder release];
    [_depForwarders release];
    [_keyPath release];
    [_headKey release];
    [_tailPath release];
    [_priorValue release];
    [super dealloc];
}

@end

/* Observations live in a side table keyed by observed object, so NSObject
 * gains no ivars. */
static NSMutableDictionary *observationsByObject(void) {
    static NSMutableDictionary *shared = nil;

    if (shared == nil) {
        shared = [[NSMutableDictionary alloc] init];
    }
    return shared;
}

// recursive: a class method of the app, such as +initialize with setKeys:triggerChange..., can run while it is held
static NSRecursiveLock *observationLock(void) {
    static NSRecursiveLock *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ shared = [[NSRecursiveLock alloc] init]; });
    return shared;
}

static NSString *observationKeyForObject(id object) {
    return [NSString stringWithFormat:@"%p", object];
}

static NSMutableArray *observationsForObject(id object, BOOL create) {
    NSString *key = observationKeyForObject(object);
    NSMutableArray *list = [observationsByObject() objectForKey:key];

    if (list == nil && create) {
        list = [NSMutableArray array];
        [observationsByObject() setObject:list forKey:key];
    }
    return list;
}


/* Dynamic NSKVONotifying_<Class> subclassing for automatic KVO on setters and
 * indexed to-many mutators. */
static NSMutableDictionary *kvoSetterKeyMap(void) {
    static NSMutableDictionary *shared = nil;
    if (shared == nil)
        shared = [[NSMutableDictionary alloc] init];
    return shared;
}

static BOOL isKVOSubclass(Class cls) {
    if (cls == Nil) return NO;
    const char *name = class_getName(cls);
    return name != NULL && strncmp(name, "NSKVONotifying_", 15) == 0;
}

static Class kvoOriginalClassOf(id obj) {
    Class c = object_getClass(obj);
    while (isKVOSubclass(c))
        c = class_getSuperclass(c);
    return c;
}

static NSString *kvoKeyForSelector(SEL sel) {
    const char *sname = sel_getName(sel);
    if (sname == NULL) return nil;
    NSString *selStr = [NSString stringWithUTF8String:sname];
    [observationLock() lock];
    NSString *mapped = [[kvoSetterKeyMap() objectForKey:selStr] retain];
    [observationLock() unlock];
    if (mapped != nil)
        return [mapped autorelease];
    size_t len = strlen(sname);
    if (len >= 5 && strncmp(sname, "set", 3) == 0 && sname[len - 1] == ':') {
        char buf[256];
        size_t klen = len - 4;
        if (klen < sizeof(buf)) {
            memcpy(buf, sname + 3, klen);
            buf[klen] = '\0';
            buf[0] = (char)tolower((unsigned char)buf[0]);
            return [NSString stringWithUTF8String:buf];
        }
    }
    return nil;
}

static Class kvoClassIMP(id self, SEL _cmd) {
    (void)_cmd;
    return kvoOriginalClassOf(self);
}

static BOOL kvoIsKVOAIMP(id self, SEL _cmd) {
    (void)self; (void)_cmd;
    return YES;
}

static void kvoSetterObjectIMP(id self, SEL _cmd, id val) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    if (key != nil) [self willChangeValueForKey:key];
    ((void (*)(id, SEL, id))superImp)(self, _cmd, val);
    if (key != nil) [self didChangeValueForKey:key];
}

static void kvoSetterInt64IMP(id self, SEL _cmd, int64_t val) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    if (key != nil) [self willChangeValueForKey:key];
    ((void (*)(id, SEL, int64_t))superImp)(self, _cmd, val);
    if (key != nil) [self didChangeValueForKey:key];
}

static void kvoSetterDoubleIMP(id self, SEL _cmd, double val) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    if (key != nil) [self willChangeValueForKey:key];
    ((void (*)(id, SEL, double))superImp)(self, _cmd, val);
    if (key != nil) [self didChangeValueForKey:key];
}

static void kvoSetterFloatIMP(id self, SEL _cmd, float val) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    if (key != nil) [self willChangeValueForKey:key];
    ((void (*)(id, SEL, float))superImp)(self, _cmd, val);
    if (key != nil) [self didChangeValueForKey:key];
}

static void kvoInsertObjectAtIndexIMP(id self, SEL _cmd, id obj, NSUInteger idx) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    NSIndexSet *set = key != nil ? [NSIndexSet indexSetWithIndex:idx] : nil;
    if (key != nil) [self willChange:NSKeyValueChangeInsertion valuesAtIndexes:set forKey:key];
    ((void (*)(id, SEL, id, NSUInteger))superImp)(self, _cmd, obj, idx);
    if (key != nil) [self didChange:NSKeyValueChangeInsertion valuesAtIndexes:set forKey:key];
}

static void kvoRemoveObjectAtIndexIMP(id self, SEL _cmd, NSUInteger idx) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    NSIndexSet *set = key != nil ? [NSIndexSet indexSetWithIndex:idx] : nil;
    if (key != nil) [self willChange:NSKeyValueChangeRemoval valuesAtIndexes:set forKey:key];
    ((void (*)(id, SEL, NSUInteger))superImp)(self, _cmd, idx);
    if (key != nil) [self didChange:NSKeyValueChangeRemoval valuesAtIndexes:set forKey:key];
}

static void kvoReplaceObjectAtIndexIMP(id self, SEL _cmd, NSUInteger idx, id obj) {
    NSString *key = kvoKeyForSelector(_cmd);
    Class orig = kvoOriginalClassOf(self);
    IMP superImp = class_getMethodImplementation(orig, _cmd);
    NSIndexSet *set = key != nil ? [NSIndexSet indexSetWithIndex:idx] : nil;
    if (key != nil) [self willChange:NSKeyValueChangeReplacement valuesAtIndexes:set forKey:key];
    ((void (*)(id, SEL, NSUInteger, id))superImp)(self, _cmd, idx, obj);
    if (key != nil) [self didChange:NSKeyValueChangeReplacement valuesAtIndexes:set forKey:key];
}

// the accessors that take several objects, which -mutableArrayValueForKey: sends as well
static void kvoInsertAtIndexesIMP(id self, SEL _cmd, NSArray *objects, NSIndexSet *indexes) {
    NSString *key = kvoKeyForSelector(_cmd);
    IMP superImp = class_getMethodImplementation(kvoOriginalClassOf(self), _cmd);
    if (key != nil) [self willChange:NSKeyValueChangeInsertion valuesAtIndexes:indexes forKey:key];
    ((void (*)(id, SEL, id, id))superImp)(self, _cmd, objects, indexes);
    if (key != nil) [self didChange:NSKeyValueChangeInsertion valuesAtIndexes:indexes forKey:key];
}

static void kvoRemoveAtIndexesIMP(id self, SEL _cmd, NSIndexSet *indexes) {
    NSString *key = kvoKeyForSelector(_cmd);
    IMP superImp = class_getMethodImplementation(kvoOriginalClassOf(self), _cmd);
    if (key != nil) [self willChange:NSKeyValueChangeRemoval valuesAtIndexes:indexes forKey:key];
    ((void (*)(id, SEL, id))superImp)(self, _cmd, indexes);
    if (key != nil) [self didChange:NSKeyValueChangeRemoval valuesAtIndexes:indexes forKey:key];
}

static void kvoReplaceAtIndexesIMP(id self, SEL _cmd, NSIndexSet *indexes, NSArray *objects) {
    NSString *key = kvoKeyForSelector(_cmd);
    IMP superImp = class_getMethodImplementation(kvoOriginalClassOf(self), _cmd);
    if (key != nil) [self willChange:NSKeyValueChangeReplacement valuesAtIndexes:indexes forKey:key];
    ((void (*)(id, SEL, id, id))superImp)(self, _cmd, indexes, objects);
    if (key != nil) [self didChange:NSKeyValueChangeReplacement valuesAtIndexes:indexes forKey:key];
}

static NSMutableDictionary *kvoSubclassMap(void) {
    static NSMutableDictionary *shared = nil;
    if (shared == nil)
        shared = [[NSMutableDictionary alloc] init];
    return shared;
}

static Class kvoEnsureSubclassForClass(Class orig) {
    const char *origName = class_getName(orig);
    if (origName == NULL) return Nil;
    /* Do not isa-swizzle CF bridged/tagged classes or metaclasses */
    if (strncmp(origName, "__NSCF", 6) == 0 || strncmp(origName, "NSCF", 4) == 0 || class_isMetaClass(orig))
        return Nil;
    NSString *key = [NSString stringWithFormat:@"%p", (void *)orig];
    NSValue *cached = [kvoSubclassMap() objectForKey:key];
    if (cached != nil)
        return (Class)[cached pointerValue];
    char kvoName[300];
    snprintf(kvoName, sizeof(kvoName), "NSKVONotifying_%s", origName);
    Class kvoCls = objc_allocateClassPair(orig, kvoName, 0);
    if (kvoCls == Nil) return Nil;
    class_addMethod(kvoCls, @selector(class), (IMP)kvoClassIMP, "#@:");
    class_addMethod(kvoCls, @selector(_isKVOA), (IMP)kvoIsKVOAIMP, "c@:");
    objc_registerClassPair(kvoCls);
    [kvoSubclassMap() setObject:[NSValue valueWithPointer:(void *)kvoCls] forKey:key];
    return kvoCls;
}

static BOOL kvoWrapKeyOnSubclass(Class orig, Class kvoCls, NSString *key) {
    if (key == nil || [key length] == 0) return NO;
    if (![orig automaticallyNotifiesObserversForKey:key]) return NO;
    const char *kname = [key UTF8String];
    if (kname == NULL || kname[0] == '\0') return NO;
    char cap = (char)toupper((unsigned char)kname[0]);
    const char *rest = kname + 1;
    BOOL wrapped = NO;
    char buf[256];

    /* 1. Standard setter set<Key>: */
    snprintf(buf, sizeof(buf), "set%c%s:", cap, rest);
    SEL setSel = sel_registerName(buf);
    Method m = class_getInstanceMethod(orig, setSel);
    if (m != NULL && method_getNumberOfArguments(m) == 3) {
        char retType[32] = {0};
        char argType[32] = {0};
        method_getReturnType(m, retType, sizeof(retType));
        method_getArgumentType(m, 2, argType, sizeof(argType));
        if (retType[0] == 'v') {
            IMP wrapper = NULL;
            switch (argType[0]) {
                case '@': case '#': wrapper = (IMP)kvoSetterObjectIMP; break;
                case 'c': case 'C': case 'B':
                case 's': case 'S': case 'i': case 'I':
                case 'l': case 'L': case 'q': case 'Q':
                    wrapper = (IMP)kvoSetterInt64IMP; break;
                case 'd': wrapper = (IMP)kvoSetterDoubleIMP; break;
                case 'f': wrapper = (IMP)kvoSetterFloatIMP; break;
                default: break;
            }
            if (wrapper != NULL) {
                if (class_getMethodImplementation(kvoCls, setSel) == class_getMethodImplementation(orig, setSel)) {
                    class_addMethod(kvoCls, setSel, wrapper, method_getTypeEncoding(m));
                }
                [kvoSetterKeyMap() setObject:key forKey:[NSString stringWithUTF8String:buf]];
                wrapped = YES;
            }
        }
    }

    /* 2. Indexed to-many mutators */
    snprintf(buf, sizeof(buf), "insertObject:in%c%sAtIndex:", cap, rest);
    SEL insSel = sel_registerName(buf);
    Method insM = class_getInstanceMethod(orig, insSel);
    if (insM != NULL) {
        if (class_getMethodImplementation(kvoCls, insSel) == class_getMethodImplementation(orig, insSel))
            class_addMethod(kvoCls, insSel, (IMP)kvoInsertObjectAtIndexIMP, method_getTypeEncoding(insM));
        [kvoSetterKeyMap() setObject:key forKey:[NSString stringWithUTF8String:buf]];
        wrapped = YES;
    }

    snprintf(buf, sizeof(buf), "removeObjectFrom%c%sAtIndex:", cap, rest);
    SEL remSel = sel_registerName(buf);
    Method remM = class_getInstanceMethod(orig, remSel);
    if (remM != NULL) {
        if (class_getMethodImplementation(kvoCls, remSel) == class_getMethodImplementation(orig, remSel))
            class_addMethod(kvoCls, remSel, (IMP)kvoRemoveObjectAtIndexIMP, method_getTypeEncoding(remM));
        [kvoSetterKeyMap() setObject:key forKey:[NSString stringWithUTF8String:buf]];
        wrapped = YES;
    }

    snprintf(buf, sizeof(buf), "replaceObjectIn%c%sAtIndex:withObject:", cap, rest);
    SEL repSel = sel_registerName(buf);
    Method repM = class_getInstanceMethod(orig, repSel);
    if (repM != NULL) {
        if (class_getMethodImplementation(kvoCls, repSel) == class_getMethodImplementation(orig, repSel))
            class_addMethod(kvoCls, repSel, (IMP)kvoReplaceObjectAtIndexIMP, method_getTypeEncoding(repM));
        [kvoSetterKeyMap() setObject:key forKey:[NSString stringWithUTF8String:buf]];
        wrapped = YES;
    }

    const struct { const char *start, *end; IMP wrapper; } plurals[] = {
        { "insert", ":atIndexes:", (IMP)kvoInsertAtIndexesIMP },
        { "remove", "AtIndexes:", (IMP)kvoRemoveAtIndexesIMP },
        { "replace", "AtIndexes:with", (IMP)kvoReplaceAtIndexesIMP },
    };
    for (size_t i = 0; i < sizeof(plurals) / sizeof(plurals[0]); i++) {
        snprintf(buf, sizeof(buf), "%s%c%s%s", plurals[i].start, cap, rest, plurals[i].end);
        if (plurals[i].wrapper == (IMP)kvoReplaceAtIndexesIMP) {
            size_t used = strlen(buf);
            snprintf(buf + used, sizeof(buf) - used, "%c%s:", cap, rest);
        }
        SEL selector = sel_registerName(buf);
        Method method = class_getInstanceMethod(orig, selector);
        if (method == NULL)
            continue;
        if (class_getMethodImplementation(kvoCls, selector) == class_getMethodImplementation(orig, selector))
            class_addMethod(kvoCls, selector, plurals[i].wrapper, method_getTypeEncoding(method));
        [kvoSetterKeyMap() setObject:key forKey:[NSString stringWithUTF8String:buf]];
        wrapped = YES;
    }

    return wrapped;
}

static void kvoEnableForObjectAndKeyPath(id obj, NSString *keyPath) {
    if (obj == nil || keyPath == nil || [keyPath length] == 0) return;
    /* Skip tagged pointers (top or bottom bit set on x86_64) */
    uintptr_t bits = (uintptr_t)obj;
    if ((bits & 1) != 0 || (bits >> 63) != 0) return;

    NSRange dot = [keyPath rangeOfString:@"."];
    NSString *topKey = (dot.location == NSNotFound) ? keyPath : [keyPath substringToIndex:dot.location];
    Class orig = kvoOriginalClassOf(obj);
    if (orig == Nil) return;

    NSMutableSet *keys = [NSMutableSet setWithObject:topKey];
    NSSet *affecting = [orig keyPathsForValuesAffectingValueForKey:topKey];
    if (affecting != nil) {
        for (NSString *ak in affecting) {
            NSRange adot = [ak rangeOfString:@"."];
            [keys addObject:(adot.location == NSNotFound) ? ak : [ak substringToIndex:adot.location]];
        }
    }

    [observationLock() lock];
    Class kvoCls = kvoEnsureSubclassForClass(orig);
    BOOL anyWrapped = NO;
    if (kvoCls != Nil) {
        for (NSString *k in keys) {
            if (kvoWrapKeyOnSubclass(orig, kvoCls, k))
                anyWrapped = YES;
        }
    }
    [observationLock() unlock];

    if (kvoCls != Nil && anyWrapped && object_getClass(obj) == orig) {
        object_setClass(obj, kvoCls);
    }
}

@implementation NSObject (NSKeyValueObserving)

// whether the object was moved to a class made for observing it: observers are kept in a table here, never by subclassing
- (BOOL)_isKVOA {
    return NO;
}

+ (BOOL)automaticallyNotifiesObserversForKey:(NSString *)key {
    return YES;
}

// dependent keys registered with +setKeys:triggerChangeNotificationsForDependentKey:, per class name
static NSMutableDictionary *dependentKeysByClass(void) {
    static NSMutableDictionary *shared = nil;

    if (shared == nil)
        shared = [[NSMutableDictionary alloc] init];
    return shared;
}

+ (void)setKeys:(NSArray *)keys triggerChangeNotificationsForDependentKey:(NSString *)dependentKey {
    [observationLock() lock];
    NSString *name = NSStringFromClass(self);
    NSMutableDictionary *table = [dependentKeysByClass() objectForKey:name];

    if (table == nil) {
        table = [NSMutableDictionary dictionary];
        [dependentKeysByClass() setObject:table forKey:name];
    }
    NSMutableSet *affecting = [table objectForKey:dependentKey];

    if (affecting == nil) {
        affecting = [NSMutableSet set];
        [table setObject:affecting forKey:dependentKey];
    }
    [affecting addObjectsFromArray:keys];
    [observationLock() unlock];
}

// the keys registered for this class and its superclasses, and +keyPathsForValuesAffecting<Key>
+ (NSSet *)keyPathsForValuesAffectingValueForKey:(NSString *)key {
    NSMutableSet *result = nil;

    [observationLock() lock];
    for (Class c = self; c != Nil; c = class_getSuperclass(c)) {
        NSSet *keys = [[dependentKeysByClass() objectForKey:NSStringFromClass(c)] objectForKey:key];

        if (keys == nil)
            continue;
        if (result == nil)
            result = [NSMutableSet set];
        [result unionSet:keys];
    }
    [observationLock() unlock];

    if ([key length] > 0) {
        NSString *name = [NSString stringWithFormat:@"keyPathsForValuesAffecting%@%@",
                                   [[key substringToIndex:1] uppercaseString], [key substringFromIndex:1]];
        SEL selector = NSSelectorFromString(name);

        if ([self respondsToSelector:selector]) {
            NSSet *keys = CF_MSGSEND(NSSet *(*)(id, SEL), self, selector);

            if (keys != nil) {
                if (result == nil)
                    result = [NSMutableSet set];
                [result unionSet:keys];
            }
        }
    }
    return result;
}

// an observation of KEYPATH also hears about the keys that affect it
static BOOL observationMatches(id object, NSKVOObservation *entry, NSString *key) {
    if ([entry->_keyPath isEqualToString:key])
        return YES;
    if (entry->_headKey != nil && [entry->_headKey isEqualToString:key])
        return YES;
    return [[[object class] keyPathsForValuesAffectingValueForKey:entry->_keyPath] containsObject:key];
}

- (void)addObserver:(NSObject *)observer
         forKeyPath:(NSString *)keyPath
            options:(NSKeyValueObservingOptions)options
            context:(void *)context {
    NSKVOObservation *entry = [[NSKVOObservation alloc] init];

    entry->_observer = observer;
    entry->_keyPath = [keyPath copy];
    entry->_options = options;
    entry->_context = context;

    NSRange dot = [keyPath rangeOfString:@"."];
    if (dot.location != NSNotFound) {
        entry->_headKey = [[keyPath substringToIndex:dot.location] copy];
        entry->_tailPath = [[keyPath substringFromIndex:dot.location + 1] copy];
    }

    [observationLock() lock];
    [observationsForObject(self, YES) addObject:entry];
    [observationLock() unlock];

    kvoEnableForObjectAndKeyPath(self, keyPath);

    if (entry->_headKey != nil) {
        NSKVONestedForwarder *fwd = [[NSKVONestedForwarder alloc] init];
        fwd->_rootObject = self;
        fwd->_rootObserver = observer;
        fwd->_rootKeyPath = [keyPath copy];
        fwd->_rootOptions = options;
        fwd->_rootContext = context;
        fwd->_childKeyPath = [entry->_tailPath copy];
        fwd->_active = YES;
        entry->_nestedForwarder = fwd;
        id child = kvoSafeValueForKey(self, entry->_headKey);
        if (child != nil)
            [fwd attachToChild:child];
    } else if (![observer isKindOfClass:[NSKVONestedForwarder class]]) {
        NSSet *depPaths = [[self class] keyPathsForValuesAffectingValueForKey:keyPath];
        for (NSString *dp in depPaths) {
            if ([dp rangeOfString:@"."].location != NSNotFound) {
                NSKVONestedForwarder *fwd = [[NSKVONestedForwarder alloc] init];
                fwd->_rootObject = self;
                fwd->_rootObserver = observer;
                fwd->_rootKeyPath = [keyPath copy];
                fwd->_rootOptions = options;
                fwd->_rootContext = context;
                fwd->_childKeyPath = [dp copy];
                fwd->_active = YES;
                if (entry->_depForwarders == nil)
                    entry->_depForwarders = [[NSMutableArray alloc] init];
                [entry->_depForwarders addObject:fwd];
                [fwd release];
                [fwd attachToChild:self];
            }
        }
    }

    [entry release];

    if (options & NSKeyValueObservingOptionInitial) {
        NSMutableDictionary *change = [NSMutableDictionary dictionary];

        [change setObject:[NSNumber numberWithUnsignedInteger:NSKeyValueChangeSetting]
                   forKey:NSKeyValueChangeKindKey];
        if (options & NSKeyValueObservingOptionNew) {
            id value = [self valueForKeyPath:keyPath];
            if (value != nil) {
                [change setObject:value forKey:NSKeyValueChangeNewKey];
            }
        }
        [observer observeValueForKeyPath:keyPath ofObject:self change:change context:context];
    }
}

- (void)removeObserver:(NSObject *)observer forKeyPath:(NSString *)keyPath {
    NSKVOObservation *removed = nil;
    [observationLock() lock];

    NSMutableArray *list = observationsForObject(self, NO);
    NSUInteger i = [list count];

    while (i-- > 0) {
        NSKVOObservation *entry = [list objectAtIndex:i];

        if (entry->_observer == observer && [entry->_keyPath isEqualToString:keyPath]) {
            removed = [entry retain];
            [list removeObjectAtIndex:i];
            break;
        }
    }
    if ([list count] == 0) {
        [observationsByObject() removeObjectForKey:observationKeyForObject(self)];
    }
    [observationLock() unlock];
    if (removed != nil) {
        [removed detachForwarders];
        [removed release];
    }
}

- (void)removeObserver:(NSObject *)observer
            forKeyPath:(NSString *)keyPath
               context:(void *)context {
    NSKVOObservation *removed = nil;
    [observationLock() lock];

    NSMutableArray *list = observationsForObject(self, NO);
    NSUInteger i = [list count];

    while (i-- > 0) {
        NSKVOObservation *entry = [list objectAtIndex:i];

        if (entry->_observer == observer && [entry->_keyPath isEqualToString:keyPath] && entry->_context == context) {
            removed = [entry retain];
            [list removeObjectAtIndex:i];
            break;
        }
    }
    if ([list count] == 0) {
        [observationsByObject() removeObjectForKey:observationKeyForObject(self)];
    }
    [observationLock() unlock];
    if (removed != nil) {
        [removed detachForwarders];
        [removed release];
    }
}

- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context {
}

- (void)willChangeValueForKey:(NSString *)key {
    [observationLock() lock];
    NSArray *list = [observationsForObject(self, NO) copy];
    [observationLock() unlock];

    NSUInteger count = [list count];
    for (NSUInteger i = 0; i < count; i++) {
        NSKVOObservation *entry = [list objectAtIndex:i];

        if (!observationMatches(self, entry, key)) {
            continue;
        }
        if (entry->_nestedForwarder != nil && entry->_headKey != nil && [entry->_headKey isEqualToString:key]) {
            [entry->_nestedForwarder attachToChild:nil];
        }
        if (entry->_options & NSKeyValueObservingOptionOld) {
            [entry->_priorValue release];
            entry->_priorValue = [[self valueForKeyPath:entry->_keyPath] retain];
        }
        if (entry->_options & NSKeyValueObservingOptionPrior) {
            NSMutableDictionary *change = [NSMutableDictionary dictionary];

            [change setObject:[NSNumber numberWithUnsignedInteger:NSKeyValueChangeSetting]
                       forKey:NSKeyValueChangeKindKey];
            [change setObject:[NSNumber numberWithBool:YES]
                       forKey:NSKeyValueChangeNotificationIsPriorKey];
            [entry->_observer observeValueForKeyPath:entry->_keyPath
                                            ofObject:self
                                              change:change
                                             context:entry->_context];
        }
    }
    [list release];
}

- (void)didChangeValueForKey:(NSString *)key {
    [observationLock() lock];
    NSArray *list = [observationsForObject(self, NO) copy];
    [observationLock() unlock];

    NSUInteger count = [list count];
    for (NSUInteger i = 0; i < count; i++) {
        NSKVOObservation *entry = [list objectAtIndex:i];

        if (!observationMatches(self, entry, key)) {
            continue;
        }
        if (entry->_nestedForwarder != nil && entry->_headKey != nil && [entry->_headKey isEqualToString:key]) {
            id child = kvoSafeValueForKey(self, entry->_headKey);
            [entry->_nestedForwarder attachToChild:child];
        }

        NSMutableDictionary *change = [NSMutableDictionary dictionary];
        [change setObject:[NSNumber numberWithUnsignedInteger:NSKeyValueChangeSetting]
                   forKey:NSKeyValueChangeKindKey];

        if (entry->_options & NSKeyValueObservingOptionOld) {
            if (entry->_priorValue != nil) {
                [change setObject:entry->_priorValue forKey:NSKeyValueChangeOldKey];
            }
            [entry->_priorValue release];
            entry->_priorValue = nil;
        }
        if (entry->_options & NSKeyValueObservingOptionNew) {
            id value = [self valueForKeyPath:entry->_keyPath];
            if (value != nil) {
                [change setObject:value forKey:NSKeyValueChangeNewKey];
            }
        }
        [entry->_observer observeValueForKeyPath:entry->_keyPath
                                        ofObject:self
                                          change:change
                                         context:entry->_context];
    }
    [list release];
}


- (void)willChangeValueForKey:(NSString *)key withSetMutation:(NSUInteger)mutationKind usingObjects:(NSSet *)objects {
    (void)mutationKind; (void)objects;
    [self willChangeValueForKey:key];
}

- (void)didChangeValueForKey:(NSString *)key withSetMutation:(NSUInteger)mutationKind usingObjects:(NSSet *)objects {
    (void)mutationKind; (void)objects;
    [self didChangeValueForKey:key];
}

- (void)willChange:(NSKeyValueChange)changeKind valuesAtIndexes:(NSIndexSet *)indexes forKey:(NSString *)key {
    [observationLock() lock];
    NSArray *list = [observationsForObject(self, NO) copy];
    [observationLock() unlock];

    NSUInteger count = [list count];
    for (NSUInteger i = 0; i < count; i++) {
        NSKVOObservation *entry = [list objectAtIndex:i];
        if (!observationMatches(self, entry, key)) continue;
        if (entry->_options & NSKeyValueObservingOptionOld) {
            [entry->_priorValue release];
            id cur = [self valueForKeyPath:entry->_keyPath];
            entry->_priorValue = ([cur isKindOfClass:[NSArray class]] && indexes != nil)
                ? [[(NSArray *)cur objectsAtIndexes:indexes] retain]
                : [cur retain];
        }
        if (entry->_options & NSKeyValueObservingOptionPrior) {
            NSMutableDictionary *change = [NSMutableDictionary dictionary];
            [change setObject:[NSNumber numberWithUnsignedInteger:changeKind] forKey:NSKeyValueChangeKindKey];
            if (indexes != nil) [change setObject:indexes forKey:NSKeyValueChangeIndexesKey];
            [change setObject:[NSNumber numberWithBool:YES] forKey:NSKeyValueChangeNotificationIsPriorKey];
            [entry->_observer observeValueForKeyPath:entry->_keyPath ofObject:self change:change context:entry->_context];
        }
    }
    [list release];
}

- (void)didChange:(NSKeyValueChange)changeKind valuesAtIndexes:(NSIndexSet *)indexes forKey:(NSString *)key {
    [observationLock() lock];
    NSArray *list = [observationsForObject(self, NO) copy];
    [observationLock() unlock];

    NSUInteger count = [list count];
    for (NSUInteger i = 0; i < count; i++) {
        NSKVOObservation *entry = [list objectAtIndex:i];
        if (!observationMatches(self, entry, key)) continue;
        NSMutableDictionary *change = [NSMutableDictionary dictionary];
        [change setObject:[NSNumber numberWithUnsignedInteger:changeKind] forKey:NSKeyValueChangeKindKey];
        if (indexes != nil) [change setObject:indexes forKey:NSKeyValueChangeIndexesKey];
        if (entry->_options & NSKeyValueObservingOptionOld) {
            if (entry->_priorValue != nil) [change setObject:entry->_priorValue forKey:NSKeyValueChangeOldKey];
            [entry->_priorValue release];
            entry->_priorValue = nil;
        }
        if (entry->_options & NSKeyValueObservingOptionNew) {
            id cur = [self valueForKeyPath:entry->_keyPath];
            id val = ([cur isKindOfClass:[NSArray class]] && indexes != nil && changeKind != NSKeyValueChangeRemoval)
                ? [(NSArray *)cur objectsAtIndexes:indexes]
                : cur;
            if (val != nil) [change setObject:val forKey:NSKeyValueChangeNewKey];
        }
        [entry->_observer observeValueForKeyPath:entry->_keyPath ofObject:self change:change context:entry->_context];
    }
    [list release];
}

@end

@implementation NSArray (NSKeyValueObserverRegistration)

- (void)addObserver:(NSObject *)observer
 toObjectsAtIndexes:(NSIndexSet *)indexes
         forKeyPath:(NSString *)keyPath
            options:(NSKeyValueObservingOptions)options
            context:(void *)context {
    NSUInteger i;

    for (i = [indexes firstIndex]; i != NSNotFound; i = [indexes indexGreaterThanIndex:i])
        [[self objectAtIndex:i] addObserver:observer forKeyPath:keyPath options:options context:context];
}

- (void)removeObserver:(NSObject *)observer
  fromObjectsAtIndexes:(NSIndexSet *)indexes
            forKeyPath:(NSString *)keyPath
               context:(void *)context {
    NSUInteger i;

    for (i = [indexes firstIndex]; i != NSNotFound; i = [indexes indexGreaterThanIndex:i])
        [[self objectAtIndex:i] removeObserver:observer forKeyPath:keyPath context:context];
}

- (void)removeObserver:(NSObject *)observer
  fromObjectsAtIndexes:(NSIndexSet *)indexes
            forKeyPath:(NSString *)keyPath {
    NSUInteger i;

    for (i = [indexes firstIndex]; i != NSNotFound; i = [indexes indexGreaterThanIndex:i])
        [[self objectAtIndex:i] removeObserver:observer forKeyPath:keyPath];
}

@end
