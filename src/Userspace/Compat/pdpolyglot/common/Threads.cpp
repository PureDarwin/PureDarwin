// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: the pthread kernel interface for guest threads.
//
// bsdthread_register, bsdthread_create and bsdthread_terminate do what the pthread
// kext does for a native process, with host threads underneath. The workqueue is
// the host kernel's: the runtime hands its callbacks to the host libpthread, and
// every host workqueue thread runs the guest's start_wqthread with the flags the
// kernel would have given it.

#include "Threads.h"

#include <errno.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/qos.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/semaphore.h>
#include <os/lock.h>
#include <pthread/qos.h>

#include <mutex>

// The host libpthread's dispatch SPI, pthread/workqueue_private.h
extern "C" {
typedef unsigned long pthread_priority_t;
typedef void (*pd_wq_worker_t)(pthread_priority_t priority);
typedef void (*pd_wq_kevent_t)(void** events, int* nevents);
typedef void (*pd_wq_workloop_t)(uint64_t* workloopId, void** events, int* nevents);
struct pd_workqueue_config {
  uint32_t flags;
  uint32_t version;
  pd_wq_kevent_t kevent_cb;
  pd_wq_workloop_t workloop_cb;
  pd_wq_worker_t workq_cb;
  uint64_t queue_serialno_offs;
  uint64_t queue_label_offs;
};
int pthread_workqueue_setup(struct pd_workqueue_config* cfg, size_t cfg_size);
int _pthread_workqueue_supported(void);
pthread_priority_t _pthread_qos_class_encode(qos_class_t qos, int relpri, unsigned long flags);
}

namespace pdpolyglot {
namespace {

// pthread kext interface, libpthread src/kern/kern_internal.h and src/pthread.c
constexpr uint32_t PTHREAD_START_CUSTOM = 0x01000000;
constexpr uint32_t PTHREAD_START_SETSCHED = 0x02000000;
constexpr uint32_t PTHREAD_START_QOSCLASS = 0x08000000;
constexpr uint32_t PTHREAD_START_TSD_BASE_SET = 0x10000000;
constexpr uint32_t PTHREAD_START_SUSPENDED = 0x20000000;
constexpr uint32_t PTHREAD_START_QOSCLASS_MASK = 0x00ffffff;
constexpr int PTHREAD_FEATURE_FALLBACK = 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x40 | 0x80 | 0x40000000;

// bsd/pthread/workqueue_syscalls.h
constexpr uint32_t WQOPS_THREAD_RETURN = 0x004;
constexpr uint32_t WQOPS_QUEUE_NEWSPISUPP = 0x010;
constexpr uint32_t WQOPS_THREAD_KEVENT_RETURN = 0x040;
constexpr uint32_t WQOPS_THREAD_WORKLOOP_RETURN = 0x100;
constexpr uint32_t WQOPS_SETUP_DISPATCH = 0x400;
// the event count that tells start_wqthread to exit the thread
constexpr int WORKQ_EXIT_THREAD_NKEVENT = -1;
constexpr uint32_t WQ_FLAG_THREAD_PRIO_SCHED = 0x00008000;
constexpr uint32_t WQ_FLAG_THREAD_PRIO_QOS = 0x00004000;
constexpr uint32_t WQ_FLAG_THREAD_PRIO_MASK = 0x00000fff;
constexpr uint32_t WQ_FLAG_THREAD_OVERCOMMIT = 0x00010000;
constexpr uint32_t WQ_FLAG_THREAD_REUSE = 0x00020000;
constexpr uint32_t WQ_FLAG_THREAD_NEWSPI = 0x00040000;
constexpr uint32_t WQ_FLAG_THREAD_KEVENT = 0x00080000;
constexpr uint32_t WQ_FLAG_THREAD_EVENT_MANAGER = 0x00100000;
constexpr uint32_t WQ_FLAG_THREAD_TSD_BASE_SET = 0x00200000;
constexpr uint32_t WQ_FLAG_THREAD_WORKLOOP = 0x00400000;

// pthread/priority_private.h
constexpr pthread_priority_t PRIORITY_OVERCOMMIT = 0x80000000u;
constexpr pthread_priority_t PRIORITY_SCHED_PRI = 0x20000000u;
constexpr pthread_priority_t PRIORITY_EVENT_MANAGER = 0x02000000u;
constexpr pthread_priority_t PRIORITY_QOS_CLASS_MASK = 0x003fff00u;
constexpr int TSD_SLOT_QOS_CLASS = 4;

// The kernel's workqueue thread stack, PTH_DEFAULT_STACKSIZE
constexpr uint64_t WqStackSize = 512 * 1024;
// Host stack under each guest thread: room for the translator as well as the guest's calls into it
constexpr size_t HostStackSize = 8 * 1024 * 1024;

GuestCpu* TheCpu;
pthread_key_t ThreadKey;
GuestThread* MainThread;
os_unfair_lock RegistryLock = OS_UNFAIR_LOCK_INIT;
GuestThread* Registry;

// What the guest registered, bsdthread_register
struct {
  bool Done;
  uint64_t ThreadStart;
  uint64_t WqThread;
  uint32_t PthreadSize;
  uint32_t TsdOffset;
  uint32_t MachThreadSelfOffset;
  int Features;
} Reg;

std::once_flag HostWorkqueueOnce;
int HostWorkqueueError;

void Unregister(GuestThread* t) {
  os_unfair_lock_lock(&RegistryLock);
  for (GuestThread** p = &Registry; *p; p = &(*p)->Next) {
    if (*p == t) {
      *p = t->Next;
      break;
    }
  }
  os_unfair_lock_unlock(&RegistryLock);
}

void FreeThread(GuestThread* t) {
  Unregister(t);
  if (TheCpu && t->CpuState) {
    TheCpu->Destroy(t);
  }
  if (t->WqAlloc) {
    munmap(reinterpret_cast<void*>(t->WqAlloc), t->WqAllocSize);
  }
  if (t->HostStack) {
    munmap(reinterpret_cast<void*>(t->HostStack), HostStackSize);
  }
  delete t;
}

void RunWorkqueue(uint32_t flags, uint64_t keventList, int keventCount);
pthread_priority_t HostThreadPriority();
uint32_t PriorityFlags(pthread_priority_t pp);

// A host thread that ends while it still owns a guest thread: workqueue threads the host retires.
// The guest's libpthread has the thread on its list, so the guest exits it first, the way the kernel has
// an idle workqueue thread do it
void ThreadKeyDestructor(void* p) {
  auto* t = static_cast<GuestThread*>(p);
  if (t->Workqueue && t->WorkqueueStarted) {
    pthread_setspecific(ThreadKey, t);
    RunWorkqueue(PriorityFlags(HostThreadPriority()), 0, WORKQ_EXIT_THREAD_NKEVENT);
    pthread_setspecific(ThreadKey, nullptr);
  }
  FreeThread(t);
}

uint64_t PageRound(uint64_t v) {
  uint64_t page = (uint64_t)getpagesize();
  return (v + page - 1) & ~(page - 1);
}

// thread_qos_t from a pthread_priority_t, 0 when it names none
uint32_t ThreadQos(pthread_priority_t pp) {
  uint32_t bits = (uint32_t)((pp & PRIORITY_QOS_CLASS_MASK) >> 8);
  return bits ? (uint32_t)__builtin_ctz(bits) + 1 : 0;
}

qos_class_t QosClass(uint32_t threadQos) {
  switch (threadQos) {
  // QOS_CLASS_MAINTENANCE, which only the private header names
  case 1: return (qos_class_t)0x05;
  case 2: return QOS_CLASS_BACKGROUND;
  case 3: return QOS_CLASS_UTILITY;
  case 4: return QOS_CLASS_DEFAULT;
  case 5: return QOS_CLASS_USER_INITIATED;
  case 6: return QOS_CLASS_USER_INTERACTIVE;
  default: return QOS_CLASS_UNSPECIFIED;
  }
}

// The upcall flags the kernel gives a workqueue thread of this priority
uint32_t PriorityFlags(pthread_priority_t pp) {
  if (pp & PRIORITY_EVENT_MANAGER) {
    return WQ_FLAG_THREAD_EVENT_MANAGER;
  }
  uint32_t flags = (pp & PRIORITY_OVERCOMMIT) ? WQ_FLAG_THREAD_OVERCOMMIT : 0;
  if (uint32_t qos = ThreadQos(pp)) {
    return flags | WQ_FLAG_THREAD_PRIO_QOS | qos;
  }
  if (pp & PRIORITY_SCHED_PRI) {
    return flags | WQ_FLAG_THREAD_PRIO_SCHED | (uint32_t)(pp & WQ_FLAG_THREAD_PRIO_MASK);
  }
  // the guest libpthread needs a priority, legacy is what an unspecified request runs at
  return flags | WQ_FLAG_THREAD_PRIO_QOS | 4;
}

// Calls fn(arg) on another stack and comes back. A host workqueue thread has the kernel's
// 512 KB stack, the translator wants more room than that.
extern "C" void pd_call_on_stack(void (*fn)(void*), void* arg, uint64_t stackTop);
#if defined(__arm64__)
__asm__(".text\n"
        ".private_extern _pd_call_on_stack\n"
        ".p2align 2\n"
        "_pd_call_on_stack:\n"
        "  stp x29, x30, [sp, #-16]!\n"
        "  mov x29, sp\n"
        "  mov sp, x2\n"
        "  mov x3, x0\n"
        "  mov x0, x1\n"
        "  blr x3\n"
        "  mov sp, x29\n"
        "  ldp x29, x30, [sp], #16\n"
        "  ret\n");
#elif defined(__x86_64__)
__asm__(".text\n"
        ".private_extern _pd_call_on_stack\n"
        ".p2align 4\n"
        "_pd_call_on_stack:\n"
        "  pushq %rbp\n"
        "  movq %rsp, %rbp\n"
        "  movq %rdx, %rsp\n"
        "  movq %rdi, %rax\n"
        "  movq %rsi, %rdi\n"
        "  callq *%rax\n"
        "  movq %rbp, %rsp\n"
        "  popq %rbp\n"
        "  retq\n");
#endif

struct WorkqueueRun {
  GuestThread* Thread;
  GuestThreadStart Start;
};

void RunOnBigStack(void* p) {
  auto* run = static_cast<WorkqueueRun*>(p);
  TheCpu->Run(run->Thread, run->Start);
}

// Runs the guest's start_wqthread on the calling host workqueue thread
void RunWorkqueue(uint32_t flags, uint64_t keventList, int keventCount) {
  Log("workqueue thread: flags 0x%x events 0x%llx count %d", flags, (unsigned long long)keventList, keventCount);
  if (Verbose && keventList) {
    // kevent_qos_s: ident, filter, flags, qos, udata, fflags, xflags, data, ext[4]
    for (int i = 0; i < keventCount && i < 16; i++) {
      const auto* e = reinterpret_cast<const uint8_t*>(keventList) + 72 * i;
      uint64_t ident, udata, ext1;
      int16_t filter;
      uint16_t evflags;
      uint32_t fflags;
      int64_t data;
      memcpy(&ident, e, 8);
      memcpy(&filter, e + 8, 2);
      memcpy(&evflags, e + 10, 2);
      memcpy(&udata, e + 16, 8);
      memcpy(&fflags, e + 24, 4);
      memcpy(&data, e + 32, 8);
      memcpy(&ext1, e + 48, 8);
      Log("  event ident 0x%llx filter %d flags 0x%x fflags 0x%x data %lld udata 0x%llx ext1 0x%llx", (unsigned long long)ident, filter,
          evflags, fflags, (long long)data, (unsigned long long)udata, (unsigned long long)ext1);
    }
  }
  GuestThread* t = CurrentThread();
  if (!t) {
    t = AdoptCurrentThread();
    t->Workqueue = true;
  }
  if (!t->WqAlloc) {
    // guard page, the stack, then the guest's pthread_t, as workq_create_threadstack lays it out
    uint64_t guard = (uint64_t)getpagesize();
    uint64_t size = guard + WqStackSize + PageRound(Reg.PthreadSize);
    void* r = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (r == MAP_FAILED) {
      Die("cannot allocate a workqueue thread stack");
    }
    mprotect(r, guard, PROT_NONE);
    t->WqAlloc = reinterpret_cast<uint64_t>(r);
    t->WqAllocSize = size;
    t->WqSelf = t->WqAlloc + guard + WqStackSize;
  }
  if (t->Port == MACH_PORT_NULL) {
    t->Port = mach_thread_self();
  }
  if (t->WorkqueueStarted) {
    flags |= WQ_FLAG_THREAD_REUSE;
  }
  t->WorkqueueStarted = true;
  flags |= WQ_FLAG_THREAD_NEWSPI | WQ_FLAG_THREAD_TSD_BASE_SET;
  t->WqReturnEvents = 0;
  t->WqReturnCount = 0;

  GuestThreadStart start {};
  start.Pc = Reg.WqThread;
  start.Sp = t->WqSelf & ~15ULL;
  start.Args[0] = t->WqSelf;
  start.Args[1] = t->Port;
  start.Args[2] = t->WqAlloc + (uint64_t)getpagesize();
  start.Args[3] = keventList;
  start.Args[4] = flags;
  start.Args[5] = (uint64_t)(int64_t)keventCount;
  start.TsdBase = Reg.TsdOffset ? t->WqSelf + Reg.TsdOffset : 0;
  if (!t->HostStack) {
    void* r = mmap(nullptr, HostStackSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (r == MAP_FAILED) {
      Die("cannot allocate a host stack for a workqueue thread");
    }
    // a guard page at the bottom
    mprotect(r, (size_t)getpagesize(), PROT_NONE);
    t->HostStack = reinterpret_cast<uint64_t>(r);
  }
  WorkqueueRun run {t, start};
  pd_call_on_stack(RunOnBigStack, &run, t->HostStack + HostStackSize);
}

void WqWorker(pthread_priority_t pp) {
  RunWorkqueue(PriorityFlags(pp), 0, 0);
}

pthread_priority_t HostThreadPriority() {
  return (pthread_priority_t)pthread_getspecific((pthread_key_t)TSD_SLOT_QOS_CLASS);
}

void WqKevent(void** events, int* nevents) {
  RunWorkqueue(WQ_FLAG_THREAD_KEVENT | PriorityFlags(HostThreadPriority()), reinterpret_cast<uint64_t>(*events), *nevents);
  // the host libpthread parks the thread with what the guest handed back
  GuestThread* t = CurrentThread();
  *events = reinterpret_cast<void*>(t->WqReturnEvents);
  *nevents = t->WqReturnCount;
}

void WqWorkloop(uint64_t*, void** events, int* nevents) {
  // the workloop id sits just below the event list, where the guest looks for it too
  RunWorkqueue(WQ_FLAG_THREAD_WORKLOOP | WQ_FLAG_THREAD_KEVENT | PriorityFlags(HostThreadPriority()), reinterpret_cast<uint64_t>(*events),
               *nevents);
  GuestThread* t = CurrentThread();
  *events = reinterpret_cast<void*>(t->WqReturnEvents);
  *nevents = t->WqReturnCount;
}

int EnsureHostWorkqueue(uint64_t serialOffset, uint64_t labelOffset) {
  std::call_once(HostWorkqueueOnce, [serialOffset, labelOffset] {
    pd_workqueue_config cfg {0, 2, WqKevent, WqWorkloop, WqWorker, serialOffset, labelOffset};
    HostWorkqueueError = pthread_workqueue_setup(&cfg, sizeof(cfg));
    if (HostWorkqueueError) {
      Log("host workqueue: error %d", HostWorkqueueError);
    } else {
      Log("host workqueue ready, queue serial number at %llu", (unsigned long long)serialOffset);
    }
  });
  return HostWorkqueueError;
}

struct CreateRequest {
  uint64_t Func;
  uint64_t FuncArg;
  uint64_t Stack;
  uint64_t Pthread;
  uint32_t Flags;
  semaphore_t Ready;
  uint32_t SyncBlocked;
};

void* GuestThreadMain(void* p) {
  CreateRequest req = *static_cast<CreateRequest*>(p);
  GuestThread* t = AdoptCurrentThread();
  t->SyncBlocked = req.SyncBlocked;

  uint32_t flags = req.Flags & ~PTHREAD_START_SUSPENDED;
  uint64_t tsd = 0;
  if (Reg.TsdOffset) {
    tsd = req.Pthread + Reg.TsdOffset;
    flags |= PTHREAD_START_TSD_BASE_SET;
    if (Reg.MachThreadSelfOffset) {
      // bsdthread_create stores the thread's port before the thread runs
      *reinterpret_cast<uint64_t*>(tsd + Reg.MachThreadSelfOffset) = t->Port;
    }
  }
  if (req.Flags & PTHREAD_START_QOSCLASS) {
    qos_class_t qos = QosClass(ThreadQos(req.Flags & PTHREAD_START_QOSCLASS_MASK));
    if (qos != QOS_CLASS_UNSPECIFIED) {
      pthread_set_qos_class_self_np(qos, 0);
    }
  }
  bool suspended = req.Flags & PTHREAD_START_SUSPENDED;
  semaphore_signal(req.Ready);
  if (suspended) {
    // the creator resumes the thread through its port when it is ready
    thread_suspend(mach_thread_self());
  }

  GuestThreadStart start {};
  start.Pc = Reg.ThreadStart;
  start.Sp = req.Stack;
  start.Args[0] = req.Pthread;
  start.Args[1] = t->Port;
  start.Args[2] = req.Func;
  start.Args[3] = req.FuncArg;
  start.Args[4] = req.Stack;
  start.Args[5] = flags;
  start.TsdBase = tsd;
  TheCpu->Run(t, start);

  // bsdthread_terminate left the guest code: the guest thread is gone
  pthread_setspecific(ThreadKey, nullptr);
  FreeThread(t);
  return nullptr;
}

} // namespace

void SetGuestCpu(GuestCpu* cpu) {
  TheCpu = cpu;
}

GuestCpu* Cpu() {
  return TheCpu;
}

GuestThread* CurrentThread() {
  return static_cast<GuestThread*>(pthread_getspecific(ThreadKey));
}

GuestThread* AdoptCurrentThread() {
  auto* t = new GuestThread();
  t->Host = pthread_self();
  // a send right the guest owns: it releases it in bsdthread_terminate
  t->Port = mach_thread_self();
  pthread_setspecific(ThreadKey, t);
  os_unfair_lock_lock(&RegistryLock);
  t->Next = Registry;
  Registry = t;
  if (!MainThread) {
    MainThread = t;
  }
  os_unfair_lock_unlock(&RegistryLock);
  return t;
}

void ForEachThread(void (*fn)(GuestThread*, void*), void* ctx) {
  os_unfair_lock_lock(&RegistryLock);
  for (GuestThread* t = Registry; t; t = t->Next) {
    fn(t, ctx);
  }
  os_unfair_lock_unlock(&RegistryLock);
}

void ThreadsAfterForkChild() {
  // only the calling thread lives on in the child
  GuestThread* self = CurrentThread();
  RegistryLock = OS_UNFAIR_LOCK_INIT;
  Registry = self;
  if (self) {
    self->Next = nullptr;
    self->Host = pthread_self();
    self->Port = mach_thread_self();
  }
}

void InitThreads() {
  pthread_key_create(&ThreadKey, ThreadKeyDestructor);
}

CallResult BsdthreadRegister(uint64_t* args) {
  // bsdthread_register(threadstart, wqthread, pthsize, data, datasize, dispatchqueue_offset)
  if (Reg.Done) {
    return {(uint64_t)EINVAL, 0, true};
  }
  Reg.ThreadStart = args[0];
  Reg.WqThread = args[1];
  Reg.PthreadSize = (uint32_t)args[2];
  auto* data = reinterpret_cast<uint8_t*>(args[3]);
  uint64_t dataSize = args[4];
  // struct _pthread_registration_data is packed: version, dispatch_queue_offset, main_qos,
  // tsd_offset, return_to_kernel_offset, mach_thread_self_offset, stack_addr_hint,
  // mutex_default_policy, joinable_offset_bits
  if (data && dataSize >= 52) {
    uint64_t version;
    memcpy(&version, data, 8);
    if (version != dataSize) {
      return {(uint64_t)EINVAL, 0, true};
    }
    uint32_t tsd, mts;
    memcpy(&tsd, data + 24, 4);
    memcpy(&mts, data + 32, 4);
    if (tsd + 8 <= Reg.PthreadSize) {
      Reg.TsdOffset = tsd;
      if (mts <= Reg.PthreadSize - tsd - 8) {
        Reg.MachThreadSelfOffset = mts;
      }
    }

    uint64_t outVersion = 52;
    memcpy(data, &outVersion, 8);
    uint64_t mainQos = 0;
    qos_class_t main = qos_class_main();
    if (main != QOS_CLASS_UNSPECIFIED) {
      mainQos = _pthread_qos_class_encode(main, 0, 0);
    }
    memcpy(data + 16, &mainQos, 8);
    // no hint: the guest keeps its own architecture's stack placement
    uint64_t hint = 0;
    memcpy(data + 36, &hint, 8);
    uint32_t policy = (uint32_t)SysctlU64("kern.pthread_mutex_default_policy", 0);
    memcpy(data + 44, &policy, 4);
  }
  Reg.Done = true;
  // The host kernel's feature set: guest threads use its workqueue and bsdthread_ctl directly
  Reg.Features = _pthread_workqueue_supported();
  if (Reg.Features <= 0) {
    Reg.Features = PTHREAD_FEATURE_FALLBACK;
  }
  Log("bsdthread_register: threadstart 0x%llx wqthread 0x%llx pthsize %u tsd %u features 0x%x", (unsigned long long)Reg.ThreadStart,
      (unsigned long long)Reg.WqThread, Reg.PthreadSize, Reg.TsdOffset, Reg.Features);
  return {(uint64_t)Reg.Features, 0, false};
}

CallResult BsdthreadCreate(uint64_t* args) {
  // bsdthread_create(func, func_arg, stack, pthread, flags)
  if (!Reg.Done || !(args[4] & PTHREAD_START_CUSTOM)) {
    return {(uint64_t)EINVAL, 0, true};
  }
  Log("bsdthread_create: func 0x%llx arg 0x%llx pthread 0x%llx flags 0x%llx", (unsigned long long)args[0], (unsigned long long)args[1],
      (unsigned long long)args[3], (unsigned long long)args[4]);
  GuestThread* creator = CurrentThread();
  // a new thread starts with its creator's mask, the host part comes with the host thread
  CreateRequest req {args[0], args[1], args[2], args[3], (uint32_t)args[4], MACH_PORT_NULL, creator ? creator->SyncBlocked : 0};
  if (semaphore_create(mach_task_self(), &req.Ready, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) {
    return {(uint64_t)ENOMEM, 0, true};
  }
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, HostStackSize);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t host;
  int err = pthread_create(&host, &attr, GuestThreadMain, &req);
  pthread_attr_destroy(&attr);
  if (err) {
    semaphore_destroy(mach_task_self(), req.Ready);
    return {(uint64_t)err, 0, true};
  }
  // the new thread has its port in the guest's TSD once this returns, as with the kernel
  semaphore_wait(req.Ready);
  semaphore_destroy(mach_task_self(), req.Ready);
  return {args[3], 0, false};
}

CallResult BsdthreadTerminate(uint64_t* args) {
  // bsdthread_terminate(stackaddr, freesize, kthport, joinsem)
  GuestThread* t = CurrentThread();
  if (t && t->WqAlloc) {
    // the runtime's own allocation, given back once and whole
    munmap(reinterpret_cast<void*>(t->WqAlloc), t->WqAllocSize);
    t->WqAlloc = 0;
  } else if (args[0] && args[1]) {
    if (t == MainThread) {
      // the main thread's stack holds argv and the environment other threads still read
      madvise(reinterpret_cast<void*>(args[0]), args[1], MADV_FREE_REUSABLE);
    } else {
      mach_vm_deallocate(mach_task_self(), args[0], args[1]);
    }
  }
  if (args[2]) {
    mach_port_deallocate(mach_task_self(), (mach_port_name_t)args[2]);
  }
  if (args[3]) {
    semaphore_signal((semaphore_t)args[3]);
  }
  if (!t) {
    Die("bsdthread_terminate on a thread the runtime does not know");
  }
  Log("thread 0x%llx terminates", (unsigned long long)args[0]);
  if (t->Workqueue) {
    // the guest let go of this workqueue thread, the next callback sets it up afresh
    t->WorkqueueStarted = false;
    t->Port = MACH_PORT_NULL;
  }
  TheCpu->Leave(t);
}

CallResult WorkqOpen(uint64_t*) {
  return {0, 0, false};
}

CallResult WorkqKernreturn(uint64_t* args) {
  // workq_kernreturn(options, item, affinity, prio)
  uint32_t op = (uint32_t)args[0];
  Log("workq_kernreturn op 0x%x item 0x%llx arg 0x%llx prio 0x%llx", op, (unsigned long long)args[1], (unsigned long long)args[2],
      (unsigned long long)args[3]);
  switch (op) {
  case WQOPS_QUEUE_NEWSPISUPP: {
    int err = EnsureHostWorkqueue((uint64_t)args[2], 0);
    return err ? CallResult {(uint64_t)err, 0, true} : CallResult {0, 0, false};
  }
  case WQOPS_SETUP_DISPATCH: {
    // struct workq_dispatch_config: version, flags, the queue serial number and label offsets.
    // The host libpthread passes them on to the host kernel when it sets up dispatch.
    uint64_t serialOffset = 0, labelOffset = 0;
    if (args[1] && args[2] >= 16) {
      memcpy(&serialOffset, reinterpret_cast<const uint8_t*>(args[1]) + 8, 8);
    }
    if (args[1] && args[2] >= 24) {
      memcpy(&labelOffset, reinterpret_cast<const uint8_t*>(args[1]) + 16, 8);
    }
    int err = EnsureHostWorkqueue(serialOffset, labelOffset);
    return err ? CallResult {(uint64_t)err, 0, true} : CallResult {0, 0, false};
  }
  case WQOPS_THREAD_RETURN:
  case WQOPS_THREAD_KEVENT_RETURN:
  case WQOPS_THREAD_WORKLOOP_RETURN: {
    GuestThread* t = CurrentThread();
    if (!t || !t->Workqueue) {
      return {(uint64_t)EINVAL, 0, true};
    }
    t->WqReturnEvents = op == WQOPS_THREAD_RETURN ? 0 : args[1];
    t->WqReturnCount = op == WQOPS_THREAD_RETURN ? 0 : (int)args[2];
    // the events handed back are changes the kernel applies, timers among them
    GuestKeventReturn(t->WqReturnEvents, (uint64_t)t->WqReturnCount);
    TheCpu->Leave(t);
  }
  default: break;
  }
  // thread requests, narrowing and event manager priority go to the host kernel as they are
  if (EnsureHostWorkqueue(0, 0)) {
    return {(uint64_t)ENOTSUP, 0, true};
  }
  constexpr uint32_t SYS_workq_kernreturn = 368;
  return HostBSD(SYS_workq_kernreturn, args);
}

} // namespace pdpolyglot
