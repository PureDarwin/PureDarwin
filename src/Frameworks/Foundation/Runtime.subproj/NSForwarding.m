/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include <fcntl.h>
#include <unistd.h>
#import <Foundation/NSInvocation.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#import <Foundation/NSObjCRuntime.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>

#if defined(__x86_64__)
#define NS_FORWARD_INT_REGS 6
struct NSForwardFrame {
    uint64_t ints[6];       /* rdi rsi rdx rcx r8 r9 */
    double floats[8][2];    /* xmm0..xmm7 */
    void *stackArguments;   /* first argument passed on the stack */
    uint64_t returnInts[2]; /* rax rdx */
    double returnFloats[2]; /* xmm0 xmm1 */
    uint64_t vectorCount;   /* rax, the count of vector registers a variadic call uses */
    long double returnLong; /* the x87 stack */
    uint64_t inMemory;      /* the caller wants the result at the address in rdi */
    uint64_t pad;
};
_Static_assert(sizeof(struct NSForwardFrame) == 256, "the trampoline below has these offsets");
#define NS_FORWARD_CALLER(frame) (((void **)(frame)->stackArguments)[-1])
#else
// arm64: x0..x7 and v0..v7, x8 for a result in memory, the caller's lr, stack arguments at the entry sp
#define NS_FORWARD_INT_REGS 8
struct NSForwardFrame {
    uint64_t ints[8];
    double floats[8][2];
    void *stackArguments;
    void *resultAddress;
    uint64_t returnInts[2];
    double returnFloats[4];
    void *caller;
    uint64_t pad;
};
_Static_assert(sizeof(struct NSForwardFrame) == 272, "the trampoline below has these offsets");
#define NS_FORWARD_CALLER(frame) ((frame)->caller)
#endif

// what the trampoline does when the handler is back
enum { NSForwardReturn = 0, NSForwardResend = 1, NSForwardReturnLong = 2 };

long NSForwardingHandler(struct NSForwardFrame *frame);
extern void __NSRegistersOfType(const char *type, char *registers, size_t *part) __attribute__((visibility("hidden")));

#if defined(__x86_64__)

// Mach-O prefixes C symbols with an underscore, ELF calls out of a shared object through the PLT
#if defined(__APPLE__)
#define NS_FWD_SYM(name) "_" #name
#define NS_FWD_CALL(name) "_" #name
#define NS_FWD_LOCAL(name) "   .private_extern _" #name "\n"
#else
#define NS_FWD_SYM(name) #name
#define NS_FWD_CALL(name) #name "@PLT"
#define NS_FWD_LOCAL(name) "   .hidden " #name "\n"
#endif

// Exceptions unwind through these frames, so each is described. Both entries differ in inMemory and in the send that
// passes the message on: with forwardingTargetForSelector: the call goes on with the registers it came with.
#define NS_FWD_TRAMPOLINE(name, inMemory, send) \
"   .p2align 4                              \n" \
NS_FWD_SYM(name) ":                         \n" \
"   .cfi_startproc                          \n" \
"   pushq %rbp                              \n" \
"   .cfi_def_cfa_offset 16                  \n" \
"   .cfi_offset %rbp, -16                   \n" \
"   movq  %rsp, %rbp                        \n" \
"   .cfi_def_cfa_register %rbp              \n" \
"   subq  $256, %rsp                        \n" \
"   movq  %rdi,    0(%rsp)                  \n" \
"   movq  %rsi,    8(%rsp)                  \n" \
"   movq  %rdx,   16(%rsp)                  \n" \
"   movq  %rcx,   24(%rsp)                  \n" \
"   movq  %r8,    32(%rsp)                  \n" \
"   movq  %r9,    40(%rsp)                  \n" \
"   movaps %xmm0,  48(%rsp)                 \n" \
"   movaps %xmm1,  64(%rsp)                 \n" \
"   movaps %xmm2,  80(%rsp)                 \n" \
"   movaps %xmm3,  96(%rsp)                 \n" \
"   movaps %xmm4, 112(%rsp)                 \n" \
"   movaps %xmm5, 128(%rsp)                 \n" \
"   movaps %xmm6, 144(%rsp)                 \n" \
"   movaps %xmm7, 160(%rsp)                 \n" \
"   movq  %rax,  216(%rsp)                  \n" \
"   leaq  16(%rbp), %rax                    \n" \
"   movq  %rax,  176(%rsp)                  \n" \
"   movq  $" #inMemory ", 240(%rsp)         \n" \
"   movq  %rsp, %rdi                        \n" \
"   callq " NS_FWD_CALL(NSForwardingHandler) "\n" \
"   cmpq  $1, %rax                          \n" \
"   je    1f                                \n" \
"   jb    2f                                \n" \
"   fldt  224(%rsp)                         \n" \
"2: movq  184(%rsp), %rax                   \n" \
"   movq  192(%rsp), %rdx                   \n" \
"   movsd 200(%rsp), %xmm0                  \n" \
"   movsd 208(%rsp), %xmm1                  \n" \
"   movq  %rbp, %rsp                        \n" \
"   .cfi_remember_state                     \n" \
"   popq  %rbp                              \n" \
"   .cfi_def_cfa %rsp, 8                    \n" \
"   retq                                    \n" \
"   .cfi_restore_state                      \n" \
"1: movq    0(%rsp), %rdi                   \n" \
"   movq    8(%rsp), %rsi                   \n" \
"   movq   16(%rsp), %rdx                   \n" \
"   movq   24(%rsp), %rcx                   \n" \
"   movq   32(%rsp), %r8                    \n" \
"   movq   40(%rsp), %r9                    \n" \
"   movaps  48(%rsp), %xmm0                 \n" \
"   movaps  64(%rsp), %xmm1                 \n" \
"   movaps  80(%rsp), %xmm2                 \n" \
"   movaps  96(%rsp), %xmm3                 \n" \
"   movaps 112(%rsp), %xmm4                 \n" \
"   movaps 128(%rsp), %xmm5                 \n" \
"   movaps 144(%rsp), %xmm6                 \n" \
"   movaps 160(%rsp), %xmm7                 \n" \
"   movq  216(%rsp), %rax                   \n" \
"   movq  %rbp, %rsp                        \n" \
"   popq  %rbp                              \n" \
"   .cfi_def_cfa %rsp, 8                    \n" \
"   jmp   " NS_FWD_CALL(send) "             \n" \
"   .cfi_endproc                            \n"

__asm__(
"   .text                                   \n"
"   .globl " NS_FWD_SYM(NSForwardingTrampoline) "\n"
NS_FWD_TRAMPOLINE(NSForwardingTrampoline, 0, objc_msgSend)
"   .globl " NS_FWD_SYM(__NSForwardingStretTrampoline) "\n"
NS_FWD_LOCAL(__NSForwardingStretTrampoline)
NS_FWD_TRAMPOLINE(__NSForwardingStretTrampoline, 1, objc_msgSend_stret)
);

extern void NSForwardingTrampoline(void);
extern void __NSForwardingStretTrampoline(void);

#define NS_HAVE_FORWARDING_TRAMPOLINE 1
#define NS_FORWARD_STRET __NSForwardingStretTrampoline

#elif defined(__arm64__) || defined(__aarch64__)

// the same frame for the C handler, filled from the arm64 argument registers
__asm__(
"   .text                                   \n"
"   .globl _NSForwardingTrampoline          \n"
"   .p2align 2                              \n"
"_NSForwardingTrampoline:                   \n"
"   .cfi_startproc                          \n"
"   stp   x29, x30, [sp, #-16]!             \n"
"   .cfi_def_cfa_offset 16                  \n"
"   .cfi_offset w30, -8                     \n"
"   .cfi_offset w29, -16                    \n"
"   mov   x29, sp                           \n"
"   .cfi_def_cfa w29, 16                    \n"
"   sub   sp, sp, #272                      \n"
"   stp   x0, x1, [sp, #0]                  \n"
"   stp   x2, x3, [sp, #16]                 \n"
"   stp   x4, x5, [sp, #32]                 \n"
"   stp   x6, x7, [sp, #48]                 \n"
"   stp   q0, q1, [sp, #64]                 \n"
"   stp   q2, q3, [sp, #96]                 \n"
"   stp   q4, q5, [sp, #128]                \n"
"   stp   q6, q7, [sp, #160]                \n"
"   add   x9, x29, #16                      \n"
"   stp   x9, x8, [sp, #192]                \n"
"   str   x30, [sp, #256]                   \n"
"   mov   x0, sp                            \n"
"   bl    _NSForwardingHandler              \n"
"   cmp   x0, #1                            \n"
"   b.eq  1f                                \n"
"   ldp   x0, x1, [sp, #208]                \n"
"   ldp   d0, d1, [sp, #224]                \n"
"   ldp   d2, d3, [sp, #240]                \n"
"   mov   sp, x29                           \n"
"   ldp   x29, x30, [sp], #16               \n"
"   ret                                     \n"
"1: ldp   x0, x1, [sp, #0]                  \n"
"   ldp   x2, x3, [sp, #16]                 \n"
"   ldp   x4, x5, [sp, #32]                 \n"
"   ldp   x6, x7, [sp, #48]                 \n"
"   ldp   q0, q1, [sp, #64]                 \n"
"   ldp   q2, q3, [sp, #96]                 \n"
"   ldp   q4, q5, [sp, #128]                \n"
"   ldp   q6, q7, [sp, #160]                \n"
"   ldr   x8, [sp, #200]                    \n"
"   mov   sp, x29                           \n"
"   ldp   x29, x30, [sp], #16               \n"
"   b     _objc_msgSend                     \n"
"   .cfi_endproc                            \n"
);

extern void NSForwardingTrampoline(void);

#define NS_HAVE_FORWARDING_TRAMPOLINE 1
// one entry is enough, the result's address has its own register
#define NS_FORWARD_STRET NSForwardingTrampoline

#endif // __x86_64__, arm64

static const char *_unqualified(const char *type) {
    while (*type != '\0' && strchr("rnNoORVA", *type) != NULL)
        type++;
    return type;
}

// PD_OBJC_UNRECOGNIZED=continue logs unrecognized selectors and returns zero
static BOOL _unrecognizedContinue(void) {
    static int state = -1;

    if (state < 0) {
        const char *value = getenv("PD_OBJC_UNRECOGNIZED");
        state = value != NULL && strcmp(value, "continue") == 0;
    }
    return state;
}

// names the gap and its caller on stderr and the console, before any abort
static void _logUnrecognized(id target, SEL selector, void *caller) {
    Dl_info info;
    char line[512];
    BOOL meta = class_isMetaClass(object_getClass(target));
    int length, fd;

    if (dladdr(caller, &info) == 0)
        info.dli_fname = "?", info.dli_fbase = NULL;
    length = snprintf(line, sizeof(line), "PD-UNRECOGNIZED %c[%s %s] from %s+0x%lx in %s[%d]\n", meta ? '+' : '-',
                      object_getClassName(target), sel_getName(selector), info.dli_fname,
                      (unsigned long)((char *)caller - (char *)info.dli_fbase), getprogname(), getpid());
    if (length <= 0)
        return;
    if (length >= (int)sizeof(line))
        length = sizeof(line) - 1;
    write(STDERR_FILENO, line, length);
    if ((fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK)) >= 0) {
        write(fd, line, length);
        close(fd);
    }
}

// takes one argument out of the caller's registers or stack, as the C calling convention put it there
static void _readArgument(struct NSForwardFrame *frame, NSInvocation *invocation, NSInteger index, const char *type,
                          unsigned *intIndex, unsigned *floatIndex, char **stackCursor) {
    char registers[5];
    size_t part, ints = 0, floats = 0;
    NSUInteger size = 0, align = 1;

    NSGetSizeAndAlignment(type, &size, &align);
    __NSRegistersOfType(type, registers, &part);
    for (const char *r = registers; *r != '\0'; r++)
        *r == 'f' ? floats++ : ints++;

#if !defined(__x86_64__)
    if (registers[0] == '\0' && size > 16) {
        // the caller made a copy and passes its address
        void *copy;

        if (*intIndex < NS_FORWARD_INT_REGS) {
            copy = (void *)(uintptr_t)frame->ints[(*intIndex)++];
        } else {
            *stackCursor = (char *)(((uintptr_t)*stackCursor + 7) & ~(uintptr_t)7);
            copy = *(void **)*stackCursor;
            *stackCursor += sizeof(void *);
        }
        [invocation setArgument:copy atIndex:index];
        return;
    }
#endif
    // a value goes in registers whole or not at all
    if (registers[0] != '\0' && *intIndex + ints <= NS_FORWARD_INT_REGS && *floatIndex + floats <= 8) {
        char value[32] = { 0 };

        for (size_t i = 0; registers[i] != '\0'; i++) {
            const void *from = registers[i] == 'f' ? (void *)frame->floats[(*floatIndex)++] : (void *)&frame->ints[(*intIndex)++];
            memcpy(value + i * part, from, part);
        }
        [invocation setArgument:value atIndex:index];
        return;
    }
#if defined(__x86_64__)
    // stack slots are eightbytes, only a long double and what holds one are aligned further
    NSUInteger slot = align > 8 ? align : 8;

    *stackCursor = (char *)(((uintptr_t)*stackCursor + slot - 1) & ~(uintptr_t)(slot - 1));
    [invocation setArgument:*stackCursor atIndex:index];
    *stackCursor += (size + 7) & ~(NSUInteger)7;
#else
    // what does not fit ends the use of that kind of register
    if (floats > 0)
        *floatIndex = 8;
    else
        *intIndex = NS_FORWARD_INT_REGS;
    // darwin arm64 packs stack arguments at their natural alignment, only structs of integers take whole words
    if (floats == 0 && (*type == '{' || *type == '(')) {
        align = 8;
        size = (size + 7) & ~(NSUInteger)7;
    }
    if (align > 1)
        *stackCursor = (char *)(((uintptr_t)*stackCursor + align - 1) & ~(uintptr_t)(align - 1));
    [invocation setArgument:*stackCursor atIndex:index];
    *stackCursor += size;
#endif
}

// leaves the result where the caller looks for it
static long _writeResult(struct NSForwardFrame *frame, NSInvocation *invocation, const char *type, NSUInteger length) {
    char registers[5], value[32] = { 0 };
    size_t part;
    unsigned ints = 0, floats = 0;
#if defined(__x86_64__)
    BOOL inMemory = frame->inMemory != 0;
    void *address = (void *)(uintptr_t)frame->ints[0];
#else
    BOOL inMemory = NO;
    void *address = frame->resultAddress;
#endif

    __NSRegistersOfType(type, registers, &part);
#if defined(__x86_64__)
    if (!inMemory && registers[0] == '\0' && length == sizeof(long double)) {
        [invocation getReturnValue:&frame->returnLong];
        return NSForwardReturnLong;
    }
#else
    inMemory = registers[0] == '\0';
#endif
    if (inMemory || registers[0] == '\0') {
        // both sides have to agree on memory, or there is no address to write to
        if (inMemory && registers[0] == '\0')
            [invocation getReturnValue:address];
        frame->returnInts[0] = (uint64_t)(uintptr_t)address;
        return NSForwardReturn;
    }
    [invocation getReturnValue:value];
    for (size_t i = 0; registers[i] != '\0'; i++) {
        void *to = registers[i] == 'f' ? (void *)&frame->returnFloats[floats++] : (void *)&frame->returnInts[ints++];
        memcpy(to, value + i * part, part);
    }
    return NSForwardReturn;
}

long NSForwardingHandler(struct NSForwardFrame *frame) {
    // the address for a result in memory comes before self and _cmd on x86_64
#if defined(__x86_64__)
    unsigned first = frame->inMemory != 0;
#else
    unsigned first = 0;
#endif
    id target = (id)(uintptr_t)frame->ints[first];
    SEL selector = (SEL)(uintptr_t)frame->ints[first + 1];
    // fast forwarding comes first, as on macOS, and only classes that implement it are asked
    // the target receives the message as if it had been sent there
    SEL fastForward = @selector(forwardingTargetForSelector:);
    id forwardTarget = (selector != fastForward && class_respondsToSelector(object_getClass(target), fastForward)) ?
        [target forwardingTargetForSelector:selector] : nil;

    if (forwardTarget != nil && forwardTarget != target) {
        frame->ints[first] = (uint64_t)(uintptr_t)forwardTarget;
        return NSForwardResend;
    }

    NSMethodSignature *signature = [target methodSignatureForSelector:selector];

    memset(frame->returnInts, 0, sizeof(frame->returnInts));
    memset(frame->returnFloats, 0, sizeof(frame->returnFloats));
    if (signature == nil) {
        _logUnrecognized(target, selector, NS_FORWARD_CALLER(frame));
        // debug aid for porting: carry on with zero instead of aborting
        if (!_unrecognizedContinue())
            [target doesNotRecognizeSelector:selector];
        return NSForwardReturn;
    }

    NSInvocation *invocation = [NSInvocation invocationWithMethodSignature:signature];
    NSUInteger count = [signature numberOfArguments];
    unsigned intIndex = first;
    unsigned floatIndex = 0;
    char *stackCursor = (char *)frame->stackArguments;

    for (NSUInteger i = 0; i < count; i++)
        _readArgument(frame, invocation, (NSInteger)i, _unqualified([signature getArgumentTypeAtIndex:i]), &intIndex, &floatIndex, &stackCursor);

    [target forwardInvocation:invocation];

    NSUInteger returnLength = [signature methodReturnLength];

    return returnLength > 0 ? _writeResult(frame, invocation, _unqualified([signature methodReturnType]), returnLength) : NSForwardReturn;
}

@implementation NSObject (NSForwarding)

// the runtime's own only abort, an app may catch this one
- (void)doesNotRecognizeSelector:(SEL)selector {
    [NSException raise:NSInvalidArgumentException format:@"-[%s %s]: unrecognized selector sent to instance %p",
                       object_getClassName(self), sel_getName(selector), self];
    abort();
}

+ (void)doesNotRecognizeSelector:(SEL)selector {
    [NSException raise:NSInvalidArgumentException format:@"+[%s %s]: unrecognized selector sent to class %p",
                       class_getName(self), sel_getName(selector), self];
    abort();
}

/* objc4's NSObject has doesNotRecognizeSelector: but no -forwardInvocation:.
 * Without this default the handler would message a selector that is itself
 * unimplemented and re-enter forwarding forever. */
- (void)forwardInvocation:(NSInvocation *)invocation {
    [self doesNotRecognizeSelector:[invocation selector]];
}

+ (void)forwardInvocation:(NSInvocation *)invocation {
    [self doesNotRecognizeSelector:[invocation selector]];
}

@end

#if ARGON_LIBOBJC2 && defined(NS_HAVE_FORWARDING_TRAMPOLINE)
#include <objc/hooks.h>

static IMP _NSForwardIMPForSelector(id receiver, SEL selector) {
    (void)receiver;
    (void)selector;
    return (IMP)NSForwardingTrampoline;
}
#endif

__attribute__((constructor))
static void _NSInstallForwardHandler(void) {
#if defined(NS_HAVE_FORWARDING_TRAMPOLINE) && ARGON_LIBOBJC2
    // libobjc2 asks for an IMP per unhandled message and calls it with the original arguments
    __objc_msg_forward2 = _NSForwardIMPForSelector;
#elif defined(NS_HAVE_FORWARDING_TRAMPOLINE)
    objc_setForwardHandler((void *)NSForwardingTrampoline,
                           (void *)NS_FORWARD_STRET);
#endif
}
