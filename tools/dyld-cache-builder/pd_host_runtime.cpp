// pd_host_runtime.cpp - the libplatform, libdispatch, uuid and Mach calls the dyld cache builder makes, on a Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <_simple.h>
#include <dispatch/dispatch.h>
#include <malloc/malloc.h>
#include <uuid/uuid.h>

#undef fcntl

// libplatform's simple strings

extern "C" _SIMPLE_STRING _simple_salloc(void)
{
    return new std::string();
}

extern "C" int _simple_sresize(_SIMPLE_STRING b)
{
    (void)b;
    return 0;
}

extern "C" void _simple_sfree(_SIMPLE_STRING b)
{
    delete (std::string*)b;
}

extern "C" const char* _simple_string(_SIMPLE_STRING b)
{
    return ((std::string*)b)->c_str();
}

extern "C" int _simple_vsprintf(_SIMPLE_STRING b, const char* fmt, va_list ap)
{
    char* s = nullptr;
    int   n = vasprintf(&s, fmt, ap);
    if ( n < 0 )
        return -1;
    ((std::string*)b)->append(s, (size_t)n);
    free(s);
    return 0;
}

extern "C" int _simple_sprintf(_SIMPLE_STRING b, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _simple_vsprintf(b, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int _simple_sappend(_SIMPLE_STRING b, const char* str)
{
    ((std::string*)b)->append(str);
    return 0;
}

extern "C" int _simple_vsnprintf(char* str, size_t size, const char* fmt, va_list ap)
{
    return vsnprintf(str, size, fmt, ap);
}

extern "C" int _simple_snprintf(char* str, size_t size, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(str, size, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" void _simple_vdprintf(int fd, const char* fmt, va_list ap)
{
    vdprintf(fd, fmt, ap);
}

extern "C" void _simple_dprintf(int fd, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vdprintf(fd, fmt, ap);
    va_end(ap);
}

extern "C" const char* _simple_getenv(const char* envp[], const char* var)
{
    if ( envp == nullptr )
        return nullptr;
    size_t len = strlen(var);
    for ( const char** p = envp; *p != nullptr; ++p ) {
        if ( strncmp(*p, var, len) == 0 && (*p)[len] == '=' )
            return &(*p)[len + 1];
    }
    return nullptr;
}

extern "C" void abort_report_np(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    abort();
}

// libdispatch: queues run work on the calling thread under the queue's lock,
// dispatch_apply spreads iterations over one thread per CPU

struct pd_dispatch_queue {
    std::recursive_mutex lock;
    std::atomic<int>     refs { 1 };
};

static pd_dispatch_queue sGlobalQueue;
static thread_local pd_dispatch_queue* tCurrentQueue = nullptr;
static thread_local bool tInApply = false;

extern "C" dispatch_queue_t dispatch_queue_create(const char* label, dispatch_queue_attr_t attr)
{
    (void)label;
    (void)attr;
    return new pd_dispatch_queue();
}

extern "C" dispatch_queue_t dispatch_get_global_queue(long priority, unsigned long flags)
{
    (void)priority;
    (void)flags;
    return &sGlobalQueue;
}

extern "C" dispatch_queue_t dispatch_get_current_queue(void)
{
    return tCurrentQueue ? tCurrentQueue : &sGlobalQueue;
}

static void runOn(dispatch_queue_t q, dispatch_block_t block)
{
    if ( q == nullptr || q == &sGlobalQueue ) {
        block();
        return;
    }
    std::lock_guard<std::recursive_mutex> guard(q->lock);
    pd_dispatch_queue* prev = tCurrentQueue;
    tCurrentQueue = q;
    block();
    tCurrentQueue = prev;
}

extern "C" void dispatch_sync(dispatch_queue_t q, dispatch_block_t block)
{
    runOn(q, block);
}

extern "C" void dispatch_async_and_wait(dispatch_queue_t q, dispatch_block_t block)
{
    runOn(q, block);
}

extern "C" void dispatch_async(dispatch_queue_t q, dispatch_block_t block)
{
    runOn(q, block);
}

extern "C" void dispatch_retain(void* object)
{
    auto q = (pd_dispatch_queue*)object;
    if ( q != nullptr && q != &sGlobalQueue )
        q->refs++;
}

extern "C" void dispatch_release(void* object)
{
    auto q = (pd_dispatch_queue*)object;
    if ( q != nullptr && q != &sGlobalQueue && --q->refs == 0 )
        delete q;
}

extern "C" void dispatch_activate(void* object)
{
    (void)object;
}

extern "C" void dispatch_once(dispatch_once_t* predicate, dispatch_block_t block)
{
    static std::mutex onceLock;
    if ( __atomic_load_n(predicate, __ATOMIC_ACQUIRE) == ~0L )
        return;
    std::lock_guard<std::mutex> guard(onceLock);
    if ( *predicate != ~0L ) {
        block();
        __atomic_store_n(predicate, ~0L, __ATOMIC_RELEASE);
    }
}

extern "C" void dispatch_apply(size_t iterations, dispatch_queue_t queue, void (^block)(size_t))
{
    (void)queue;
    unsigned ncpu = std::thread::hardware_concurrency();
    if ( const char* env = getenv("PD_CACHE_BUILDER_JOBS") )
        ncpu = (unsigned)atoi(env);
    // nested applies run on the thread that is already one of the workers
    if ( tInApply || iterations < 2 || ncpu < 2 ) {
        for ( size_t i = 0; i != iterations; ++i )
            block(i);
        return;
    }
    std::atomic<size_t> next { 0 };
    auto worker = [&]() {
        tInApply = true;
        for ( size_t i = next++; i < iterations; i = next++ )
            block(i);
        tInApply = false;
    };
    size_t nthreads = std::min<size_t>(ncpu, iterations);
    std::vector<std::thread> threads;
    for ( size_t t = 1; t < nthreads; ++t )
        threads.emplace_back(worker);
    worker();
    for ( std::thread& t : threads )
        t.join();
}

extern "C" void dispatch_apply_f(size_t iterations, dispatch_queue_t queue, void* context, void (*work)(void*, size_t))
{
    dispatch_apply(iterations, queue, ^(size_t i) {
        work(context, i);
    });
}

struct pd_dispatch_semaphore {
    std::mutex              lock;
    std::condition_variable cond;
    long                    value;
};

extern "C" dispatch_semaphore_t dispatch_semaphore_create(long value)
{
    auto s = new pd_dispatch_semaphore();
    s->value = value;
    return s;
}

// every wait is forever, the callers pass DISPATCH_TIME_FOREVER
extern "C" long dispatch_semaphore_wait(dispatch_semaphore_t s, dispatch_time_t timeout)
{
    (void)timeout;
    std::unique_lock<std::mutex> guard(s->lock);
    s->cond.wait(guard, [s] { return s->value > 0; });
    --s->value;
    return 0;
}

extern "C" long dispatch_semaphore_signal(dispatch_semaphore_t s)
{
    std::lock_guard<std::mutex> guard(s->lock);
    ++s->value;
    s->cond.notify_one();
    return 0;
}

struct pd_dispatch_source { };

extern "C" dispatch_source_t dispatch_source_create(dispatch_source_type_t type, uintptr_t handle, unsigned long mask, dispatch_queue_t queue)
{
    (void)type;
    (void)handle;
    (void)mask;
    (void)queue;
    return new pd_dispatch_source();
}

extern "C" void dispatch_source_set_event_handler(dispatch_source_t source, dispatch_block_t handler)
{
    (void)source;
    (void)handler;
}

extern "C" void dispatch_source_set_cancel_handler(dispatch_source_t source, dispatch_block_t handler)
{
    (void)source;
    (void)handler;
}

extern "C" void dispatch_source_cancel(dispatch_source_t source)
{
    (void)source;
}

// libc's uuid calls

extern "C" void uuid_clear(uuid_t uu)
{
    memset(uu, 0, sizeof(uuid_t));
}

extern "C" void uuid_copy(uuid_t dst, const uuid_t src)
{
    memcpy(dst, src, sizeof(uuid_t));
}

extern "C" int uuid_compare(const uuid_t a, const uuid_t b)
{
    return memcmp(a, b, sizeof(uuid_t));
}

extern "C" int uuid_is_null(const uuid_t uu)
{
    for ( int i = 0; i != 16; ++i ) {
        if ( uu[i] != 0 )
            return 0;
    }
    return 1;
}

extern "C" void uuid_generate_random(uuid_t out)
{
    if ( getentropy(out, sizeof(uuid_t)) != 0 ) {
        for ( int i = 0; i != 16; ++i )
            out[i] = (unsigned char)random();
    }
    out[6] = (out[6] & 0x0F) | 0x40;
    out[8] = (out[8] & 0x3F) | 0x80;
}

extern "C" void uuid_generate(uuid_t out)
{
    uuid_generate_random(out);
}

static void unparse(const uuid_t uu, char* out, const char* hex)
{
    char* p = out;
    for ( int i = 0; i != 16; ++i ) {
        if ( i == 4 || i == 6 || i == 8 || i == 10 )
            *p++ = '-';
        *p++ = hex[uu[i] >> 4];
        *p++ = hex[uu[i] & 0xF];
    }
    *p = '\0';
}

extern "C" void uuid_unparse_upper(const uuid_t uu, char* out)
{
    unparse(uu, out, "0123456789ABCDEF");
}

extern "C" void uuid_unparse_lower(const uuid_t uu, char* out)
{
    unparse(uu, out, "0123456789abcdef");
}

extern "C" void uuid_unparse(const uuid_t uu, char* out)
{
    uuid_unparse_upper(uu, out);
}

extern "C" int uuid_parse(const char* in, uuid_t uu)
{
    if ( strlen(in) != 36 )
        return -1;
    int n = 0;
    for ( int i = 0; i < 36 && n < 16; ) {
        if ( in[i] == '-' ) {
            ++i;
            continue;
        }
        unsigned v;
        if ( sscanf(&in[i], "%2x", &v) != 1 )
            return -1;
        uu[n++] = (unsigned char)v;
        i += 2;
    }
    return n == 16 ? 0 : -1;
}

// Darwin calls with a plain answer on the Linux host

extern "C" int pd_host_fcntl(int fd, int cmd, ...)
{
    va_list ap;
    va_start(ap, cmd);
    void* arg = va_arg(ap, void*);
    va_end(ap);
    if ( cmd == F_GETPATH ) {
        char link[64];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
        ssize_t n = readlink(link, (char*)arg, PATH_MAX - 1);
        if ( n < 0 )
            return -1;
        ((char*)arg)[n] = '\0';
        return 0;
    }
    return fcntl(fd, cmd, arg);
}

extern "C" ssize_t fsgetpath(char* buf, size_t size, fsid_t* fsid, uint64_t objid)
{
    (void)buf;
    (void)size;
    (void)fsid;
    (void)objid;
    errno = ENOTSUP;
    return -1;
}

extern "C" int openbyid_np(void* fsid, void* objid, int flags)
{
    (void)fsid;
    (void)objid;
    (void)flags;
    errno = ENOTSUP;
    return -1;
}

extern "C" int sysctlbyname(const char* name, void* oldp, size_t* oldlenp, void* newp, size_t newlen)
{
    (void)name;
    (void)oldp;
    (void)oldlenp;
    (void)newp;
    (void)newlen;
    errno = ENOENT;
    return -1;
}

extern "C" int getfsstat(struct statfs* buf, int bufsize, int flags)
{
    (void)buf;
    (void)bufsize;
    (void)flags;
    errno = ENOTSUP;
    return -1;
}

extern "C" int getattrlist(const char* path, void* alist, void* buf, size_t size, unsigned int options)
{
    (void)path;
    (void)alist;
    (void)buf;
    (void)size;
    (void)options;
    errno = ENOTSUP;
    return -1;
}

extern "C" int getattrlistbulk(int fd, void* alist, void* buf, size_t size, uint64_t options)
{
    (void)fd;
    (void)alist;
    (void)buf;
    (void)size;
    (void)options;
    errno = ENOTSUP;
    return -1;
}

extern "C" kern_return_t mach_port_deallocate(mach_port_t task, mach_port_t name)
{
    (void)task;
    (void)name;
    return KERN_SUCCESS;
}

extern "C" int issetugid(void)
{
    return 0;
}

extern "C" mach_port_t mach_thread_self(void)
{
    return 2;
}

extern "C" mach_port_t task_self_trap(void)
{
    return mach_task_self();
}

extern "C" kern_return_t thread_switch(mach_port_t thread, int option, uint32_t time)
{
    (void)thread;
    (void)option;
    (void)time;
    sched_yield();
    return KERN_SUCCESS;
}

extern "C" int pthread_key_init_np(int key, void (*destructor)(void*))
{
    (void)key;
    (void)destructor;
    return ENOTSUP;
}

// glibc's malloc owns every heap pointer
extern "C" malloc_zone_t* malloc_zone_from_ptr(const void* p)
{
    static char zone;
    return p ? (malloc_zone_t*)&zone : nullptr;
}
