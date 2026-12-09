// NSBlock.m - the Objective-C classes behind the Blocks runtime's _NSConcrete*Block storage
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0

// libSystem reserves the class storage, CoreFoundation fills it in, as Apple's does
// so any process with CF loaded can message a block (retain, copy, put it in a collection)

#import <objc/NSObject.h>
#include <objc/runtime.h>

extern void *_Block_copy(const void *block);
extern void _Block_release(const void *block);

extern void *_NSConcreteStackBlock[32];
extern void *_NSConcreteGlobalBlock[32];
extern void *_NSConcreteMallocBlock[32];

// objc4 exports it without a public header entry
extern Class objc_initializeClassPair(Class superclass, const char *name, Class cls, Class meta);

// copying a block is the Blocks runtime's copy, which is what moves it off the stack
@interface NSBlock : NSObject
@end

@implementation NSBlock

- (id)copyWithZone:(void *)zone {
    return (id)_Block_copy((const void *)self);
}

- (id)copy {
    return (id)_Block_copy((const void *)self);
}

#if ARGON_LIBOBJC2
// libobjc2 keeps the block classes empty until a root is chosen for them, NSBlock is it.
// a block is counted by the Blocks runtime, which also leaves stack and global blocks alone
extern BOOL objc_create_block_classes_as_subclasses_of(Class super);

+ (void)load {
    objc_create_block_classes_as_subclasses_of(self);
}

- (id)retain {
    return (id)_Block_copy((const void *)self);
}

- (oneway void)release {
    _Block_release((const void *)self);
}

- (id)autorelease {
    extern id objc_autorelease(id);
    return objc_autorelease(self);
}

- (NSUInteger)retainCount {
    return 1;
}
#endif

@end

// retaining or autoreleasing a stack block is a no-op, only copy promotes it to the heap
static id __NSStackBlockRetain(id self, SEL _cmd) {
    return self;
}

static id __NSStackBlockAutorelease(id self, SEL _cmd) {
    return self;
}

static void __NSBlockReleaseNoop(id self, SEL _cmd) {
}

static NSUInteger __NSStackBlockRetainCount(id self, SEL _cmd) {
    return 1;
}

// a global block is a compile-time constant with no lifetime to manage
static id __NSGlobalBlockRetain(id self, SEL _cmd) {
    return self;
}

static id __NSGlobalBlockCopy(id self, SEL _cmd, void *zone) {
    return self;
}

static NSUInteger __NSGlobalBlockRetainCount(id self, SEL _cmd) {
    return NSUIntegerMax;
}

// a heap block is reference counted by the Blocks runtime
static id __NSMallocBlockRetain(id self, SEL _cmd) {
    return (id)_Block_copy((const void *)self);
}

static void __NSMallocBlockRelease(id self, SEL _cmd) {
    _Block_release((const void *)self);
}

// a weak reference to a heap block retains it through the Blocks runtime too, or the
// runtime's own count is bypassed and the next release frees a block still in use.
// The flags word follows the isa, with the count in bits 1-15 and bit 0 set while it is freed
struct __NSBlockHeader {
    void *isa;
    volatile int flags;
};

static BOOL __NSMallocBlockRetainWeakReference(id self, SEL _cmd) {
    int flags = ((struct __NSBlockHeader *)self)->flags;

    if ((flags & 0x0001) != 0 || (flags & 0xfffe) == 0)
        return NO;
    _Block_copy((const void *)self);
    return YES;
}

static BOOL __NSMallocBlockAllowsWeakReference(id self, SEL _cmd) {
    int flags = ((struct __NSBlockHeader *)self)->flags;

    return (flags & 0x0001) == 0 && (flags & 0xfffe) != 0;
}

// libobjc2 builds the block classes itself, objc4 leaves that to us
#if !ARGON_LIBOBJC2
// the class objects live in libSystem's arrays where the ABI puts them, their metaclasses here
static void *__NSStackBlockMeta[32];
static void *__NSGlobalBlockMeta[32];
static void *__NSMallocBlockMeta[32];

// a second load finds the name taken, and the first load's classes are still installed
static Class __NSBuildBlockClass(void *storage, void *metaStorage, const char *name) {
    return objc_initializeClassPair([NSBlock class], name, (Class)storage, (Class)metaStorage);
}

__attribute__((constructor))
static void __NSBlockClassesInit(void) {
    Class cls;

    cls = __NSBuildBlockClass(_NSConcreteStackBlock, __NSStackBlockMeta, "__NSStackBlock__");
    if (cls != Nil) {
        class_addMethod(cls, @selector(retain), (IMP)__NSStackBlockRetain, "@@:");
        class_addMethod(cls, @selector(release), (IMP)__NSBlockReleaseNoop, "v@:");
        class_addMethod(cls, @selector(autorelease), (IMP)__NSStackBlockAutorelease, "@@:");
        class_addMethod(cls, @selector(retainCount), (IMP)__NSStackBlockRetainCount, "Q@:");
        objc_registerClassPair(cls);
    }

    cls = __NSBuildBlockClass(_NSConcreteGlobalBlock, __NSGlobalBlockMeta, "__NSGlobalBlock__");
    if (cls != Nil) {
        class_addMethod(cls, @selector(retain), (IMP)__NSGlobalBlockRetain, "@@:");
        class_addMethod(cls, @selector(release), (IMP)__NSBlockReleaseNoop, "v@:");
        class_addMethod(cls, @selector(copyWithZone:), (IMP)__NSGlobalBlockCopy, "@@:^v");
        class_addMethod(cls, @selector(retainCount), (IMP)__NSGlobalBlockRetainCount, "Q@:");
        objc_registerClassPair(cls);
    }

    cls = __NSBuildBlockClass(_NSConcreteMallocBlock, __NSMallocBlockMeta, "__NSMallocBlock__");
    if (cls != Nil) {
        class_addMethod(cls, @selector(retain), (IMP)__NSMallocBlockRetain, "@@:");
        class_addMethod(cls, @selector(release), (IMP)__NSMallocBlockRelease, "v@:");
        class_addMethod(cls, @selector(retainWeakReference), (IMP)__NSMallocBlockRetainWeakReference, "c@:");
        class_addMethod(cls, @selector(allowsWeakReference), (IMP)__NSMallocBlockAllowsWeakReference, "c@:");
        objc_registerClassPair(cls);
    }
}
#endif
