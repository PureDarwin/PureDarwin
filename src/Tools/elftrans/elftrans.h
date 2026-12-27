// elftrans.h - Linux x86-64 / AArch64 types and what the loader and syscall translation share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ELFTRANS_H
#define ELFTRANS_H

#include <mach/mach.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>

#if defined(__aarch64__) && !defined(ELFTRANS_FEX)
#define ELFTRANS_GUEST_ARM64 1
#endif

// 32-bit x86 programs (compat32.c), on PureDarwin's own x86-64 kernel alone
#if defined(__x86_64__) && !defined(ELFTRANS_FEX) && !defined(ELFTRANS_HOST_MACOS)
#define ELFTRANS_COMPAT32 1
extern uint8_t elftrans_guest32;
#else
#define elftrans_guest32 0
#endif

extern size_t elftrans_page;
#define PAGE elftrans_page
#define GUEST_LO 0x10000UL
#define GUEST_HI 0x100000000UL
#define MACHO_LO 0x100000000UL
// on stock macOS only the guest window's first 1 GB stays reserved, for ELF images and brk, the rest is given
// back at start for mappings that must be below 4 GB
#define GUEST_KEPT 0x40000000UL
#define MACHO_HI 0x1000000000UL
// the name a guest's DYLD_ variables carry across an exec of elftrans, which the host's dyld must not read as its own
#define GUEST_DYLD "elftrans_guest_DYLD_"
// the host's x86_64 commpage and the guest's stand-in for it, the last 2 MB of the Mach-O reservation
#define COMMPAGE_HOST 0x7fffffe00000UL
#define COMMPAGE_SPAN 0x2000UL
#define COMMPAGE_ALIAS (MACHO_HI - 0x200000UL)
extern uintptr_t elftrans_commpage;
int in_macho_space(uintptr_t lo, uintptr_t hi);
extern _Atomic unsigned elftrans_maps_generation;
const char *elftrans_shm_guest_name(const char *host, char *out, size_t size);

// the guest's registers at a syscall or a signal, saved on its stack on the way in, loaded back on the way out
#ifdef ELFTRANS_GUEST_ARM64
#define A64_FPSTATE_SIZE 528UL
typedef struct {
    uint64_t x[31];       // x0..x30 (x29=fp, x30=lr), offset 0..247
    uint64_t sp;          // offset 248
    uint64_t pc;          // offset 256
    uint64_t pstate;      // offset 264
    uint64_t fpstate;     // offset 272: 528-byte FPSIMD save area (q0..q31 + fpsr + fpcr)
    uint64_t kind;        // offset 280
    uint64_t orig_x0;     // offset 288: x0 before syscall, restored on ERESTARTSYS
    struct GsBlock *gs;   // offset 296: per-thread TPIDRRO_EL0 swap block
} GuestRegs;

#define SYS_NR(r)     ((r)->x[8])
#define SYS_ARG0(r)   ((r)->x[0])
#define SYS_ARG1(r)   ((r)->x[1])
#define SYS_ARG2(r)   ((r)->x[2])
#define SYS_ARG3(r)   ((r)->x[3])
#define SYS_ARG4(r)   ((r)->x[4])
#define SYS_ARG5(r)   ((r)->x[5])
#define SYS_RET(r)    ((r)->x[0])
#define GUEST_SP(r)   ((r)->sp)
#define GUEST_PC(r)   ((r)->pc)
#define SYS_INSN_LEN  4
#else
typedef struct {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip, rflags;
    uint64_t xsave, kind, orig_rax;
    struct GsBlock *gs;
    // the frame iretq returns through when every register must come back as it was (FRAME_SIGNAL)
    uint64_t iret[5];
    // a 32-bit guest's selectors (compat32.c)
    uint16_t cs, ss, ds, es, fs, gs_selector;
} GuestRegs;

#define SYS_NR(r)     ((r)->rax)
#define SYS_ARG0(r)   ((r)->rdi)
#define SYS_ARG1(r)   ((r)->rsi)
#define SYS_ARG2(r)   ((r)->rdx)
#define SYS_ARG3(r)   ((r)->r10)
#define SYS_ARG4(r)   ((r)->r8)
#define SYS_ARG5(r)   ((r)->r9)
#define SYS_RET(r)    ((r)->rax)
#define GUEST_SP(r)   ((r)->rsp)
#define GUEST_PC(r)   ((r)->rip)
#define SYS_INSN_LEN  2
#endif

// per-thread TLS register swap block: on x86_64 shares %gs with libSystem TSD (ARCH_SET_GS);
// on AArch64 shares TPIDRRO_EL0 with libSystem TSD (elfaot rewrites mrs tpidr_el0 -> tpidrro_el0).
// Sits at the base of the thread's 64 KB aligned signal stack so signal handlers find it from sp
// before touching TLS. active says the guest's base is currently loaded.
typedef struct GsBlock {
    uint64_t host, guest, active;
    uint32_t magic, pad;
} GsBlock;
#define GS_BLOCK_MAGIC 0x47534253U
#define SIGNAL_STACK_SIZE 0x10000UL
GsBlock *elftrans_gs_block(void);
int elftrans_signal_stack(void);
int macho_patch(uintptr_t address, size_t length, int fd, off_t offset, int prot, int fresh);

#ifdef ELFTRANS_FEX
#define ELFTRANS_GS_HANDLER(name, handler) \
    static inline void name(int _s, siginfo_t *_i, void *_c) { handler(_s, _i, _c); }
#elif defined(__aarch64__)
#define ELFTRANS_GS_HANDLER(name, handler) \
    void name(int, siginfo_t *, void *); \
    __asm__(".text\n" \
        ".globl _" #name "\n" \
        ".p2align 2\n" \
        "_" #name ":\n" \
        "    mov x9, sp\n" \
        "    and x9, x9, #~0xffff\n" \
        "    ldr w10, [x9, #24]\n" \
        "    movz w11, #0x4253\n" \
        "    movk w11, #0x4753, lsl #16\n" \
        "    cmp w10, w11\n" \
        "    b.ne 1f\n" \
        "    ldr x10, [x9, #16]\n" \
        "    cbz x10, 1f\n" \
        "    stp x0, x1, [sp, #-48]!\n" \
        "    stp x2, x3, [sp, #16]\n" \
        "    stp x9, x30, [sp, #32]\n" \
        "    str xzr, [x9, #16]\n" \
        "    ldr x0, [x9, #0]\n" \
        "    mov x3, #2\n" \
        "    movz x16, #0x8000, lsl #16\n" \
        "    svc #0x80\n" \
        "    ldp x0, x1, [sp, #0]\n" \
        "    ldp x2, x3, [sp, #16]\n" \
        "    bl _" #handler "\n" \
        "    ldp x9, x30, [sp, #32]\n" \
        "    add sp, sp, #48\n" \
        "    mov x10, #1\n" \
        "    str x10, [x9, #16]\n" \
        "    ldr x0, [x9, #8]\n" \
        "    mov x3, #2\n" \
        "    movz x16, #0x8000, lsl #16\n" \
        "    svc #0x80\n" \
        "    ret\n" \
        "1:  b _" #handler "\n");
#else
// a signal handler's way in: neither the kernel nor libSystem's trampoline touches %gs around a handler, so the
// guest's base can still be loaded. The prologue puts libSystem's back before the C handler, the epilogue the
// guest's again for the trampoline's return (a handler that sends the thread to elftrans_entry has it taken
// out there). A thread without a block is passed straight through
#define ELFTRANS_GS_HANDLER(name, handler) \
    void name(int, siginfo_t *, void *); \
    __asm__(".text\n" \
        ".globl _" #name "\n" \
        "_" #name ":\n" \
        "    movq %rsp, %rax\n" \
        "    andq $-0x10000, %rax\n" \
        "    cmpl $0x47534253, 24(%rax)\n" \
        "    jne 1f\n" \
        "    cmpq $0, 16(%rax)\n" \
        "    je 1f\n" \
        "    pushq %rdi\n" \
        "    pushq %rsi\n" \
        "    pushq %rdx\n" \
        "    pushq %rax\n" \
        "    movq $0, 16(%rax)\n" \
        "    movq 0(%rax), %rdi\n" \
        "    movl $0x3000003, %eax\n" \
        "    syscall\n" \
        "    popq %rax\n" \
        "    popq %rdx\n" \
        "    popq %rsi\n" \
        "    popq %rdi\n" \
        "    pushq %rax\n" \
        "    callq _" #handler "\n" \
        "    popq %rax\n" \
        "    movq $1, 16(%rax)\n" \
        "    movq 8(%rax), %rdi\n" \
        "    movl $0x3000003, %eax\n" \
        "    syscall\n" \
        "    retq\n" \
        "1:  jmp _" #handler "\n");
#endif

#define FRAME_SYSCALL 0
#define FRAME_SIGNAL 1
// a syscall interrupted by a signal: restarted, or EINTR when the handler has no SA_RESTART
#define LINUX_ERESTARTSYS (-512)
// select, poll and sigsuspend: restarted when no handler ran, else EINTR whatever SA_RESTART says
#define LINUX_ERESTARTNOINTR (-513)
#define LINUX_ERESTARTNOHAND (-514)
// rt_sigreturn put back every register itself
#define SYSCALL_RESTORED (-4096)

typedef struct {
    int64_t sec, nsec;
} LinuxTime;

#ifdef ELFTRANS_GUEST_ARM64
// asm-generic/stat.h (128 bytes)
typedef struct {
    uint64_t dev, ino;
    uint32_t mode, nlink, uid, gid;
    uint64_t rdev;
    uint64_t pad1;
    int64_t size;
    int32_t blksize, pad2;
    int64_t blocks;
    LinuxTime atime, mtime, ctime;
    uint32_t unused[2];
} LinuxStat;
#else
typedef struct {
    uint64_t dev, ino, nlink;
    uint32_t mode, uid, gid, pad;
    uint64_t rdev;
    int64_t size, blksize, blocks;
    LinuxTime atime, mtime, ctime;
    int64_t unused[3];
} LinuxStat;
#endif

typedef struct {
    uint64_t type, bsize, blocks, bfree, bavail, files, ffree;
    uint32_t fsid[2];
    uint64_t namelen, frsize, flags, spare[4];
} LinuxStatfs;

typedef struct {
    uint64_t ino;
    int64_t offset;
    uint16_t length;
    uint8_t type;
    char name[];
} LinuxDirent;

typedef struct {
    void *name;
    uint32_t name_length, name_padding;
    struct iovec *iov;
    uint32_t iov_count, iov_padding;
    void *control;
    uint32_t control_length, control_padding;
    int32_t flags;
} LinuxMsgHdr;

typedef struct {
    uint64_t length;
    int32_t level, type;
} LinuxCmsg;

typedef struct {
    uintptr_t handler;
    uint64_t flags;
    uintptr_t restorer;
    uint64_t mask;
} LinuxSigaction;

typedef struct {
    uint64_t current, maximum;
} LinuxRlimit;

typedef struct {
    uintptr_t next;
} LinuxRobustNode;

typedef struct {
    LinuxRobustNode list;
    long futex_offset;
    uintptr_t pending;
} LinuxRobustHead;

static inline uintptr_t
round_down(uintptr_t n)
{
    return n & ~(PAGE - 1);
}

static inline uintptr_t
round_up(uintptr_t n)
{
    return (n + PAGE - 1) & ~(PAGE - 1);
}

// loader side: converted images, their syscall sites and the AOT cache
extern uintptr_t guest_library_bias;
extern pthread_mutex_t sites_lock;
int publish_sites(uintptr_t remove_lo, uintptr_t remove_hi, const uintptr_t *added, size_t add_count);
uintptr_t vdso_make(void);
int is_syscall_site(uintptr_t site);
int register_mapped_aot(int fd, off_t offset, uintptr_t address, size_t length);
int elftrans_guest_child(pid_t pid);
int elftrans_take_converter(pid_t pid, int status);
int prepare_aot(const char *source, char *out, size_t capacity);
const char *elftrans_source_of(const char *path);
int is_elf_path(const char *path);
int aot_open(int fd);
int in_guest_space(uintptr_t lo, uintptr_t hi);

// follow.c
void follow_mapped(uintptr_t at, size_t length, int prot, int fd, off_t offset);
int follow_protect(uintptr_t at, size_t length, int prot);
void follow_unmapped(uintptr_t at, size_t length);

// the part of the low 4 GB the program has nothing in, which nothing of the host's may come to be in
#ifdef ELFTRANS_FEX
// nothing keeps the low space there
static inline int low_space_keep(uintptr_t lo, uintptr_t hi) { (void)lo, (void)hi; return 0; }
static inline int low_space_take(uintptr_t lo, uintptr_t hi) { (void)lo, (void)hi; return 0; }
static inline int low_space_unmap(uintptr_t lo, size_t size) { return munmap((void *)lo, size); }
#else
int low_space_keep(uintptr_t lo, uintptr_t hi);
int low_space_take(uintptr_t lo, uintptr_t hi);
int low_space_unmap(uintptr_t lo, size_t size);
#endif
#define LOW_SPACE_TAG 250

// syscall side: syscalls from converted sites trap, any other syscall arrives as EXC_SYSCALL
extern uint64_t xsave_size;
uintptr_t push_frame(GuestRegs *g, uint64_t kind);
void elftrans_entry(void);
_Noreturn void elftrans_restore(const GuestRegs *r);
long linux_error(int error);
long guest_struct(void *out, size_t known, size_t least, const void *guest, size_t size);
void elftrans_set_trace(unsigned limit);
void elftrans_set_brk(uintptr_t end);
int elftrans_install(void);

#ifdef ELFTRANS_COMPAT32
// compat32.c
int compat32_is(const char *path);
int compat32_run(const char *path, const char *name, int argc, char *const *argv, char *const *envp, const uint32_t *ids);
int compat32_region(uint64_t *at, uint64_t *size);
int compat32_trap(int native, void *context);
void compat32_divert(void *context, uint64_t kind);
int compat32_thread_start(void *made);
void compat32_thread_end(void);
void compat32_tls_free(void *made);
void compat32_fork_prepare(void);
void compat32_fork_done(int child);
int compat32_no_restart(long nr);
long compat32_syscall(const GuestRegs *r);
void signals_set_mask(uint64_t mask);
#endif

// futex.c
long linux_futex(int *address, int operation, int value, const struct timespec *timeout, uint32_t bitset, int *address2,
    int tid);
void futex_wake_all_kinds(int *address, int limit);
void futex_signalled(void);
void futex_lend(uintptr_t at, size_t size);
void futex_fork_prepare(void);
void futex_fork_parent(void);
void futex_fork_child(void);

// fds.c
void fds_start(void);
void fds_limit(LinuxRlimit *out);
long fds_set_limit(const LinuxRlimit *wanted);
void fds_exec(int before);
int fds_hide(int fd);
int fds_hidden(int fd);
int fds_shared_dir(const char *name, char *out, size_t size);
int fds_list(int **out);
void elftrans_forget_fd(int fd);
long sys_close_range(GuestRegs *r);
long sys_sendfile(GuestRegs *r);
long sys_copy_file_range(GuestRegs *r);
long sys_fallocate(GuestRegs *r);
long sys_preadv(GuestRegs *r);
long sys_utime(GuestRegs *r);
long sys_sync_part(GuestRegs *r);
long sys_readahead(GuestRegs *r);

// tty.c
// libSystem has it, the SDK's header only the routine below it
kern_return_t mach_vm_remap(mach_port_name_t target, mach_vm_address_t *address, mach_vm_size_t size,
    mach_vm_offset_t mask, int flags, mach_port_name_t source, mach_vm_address_t from, boolean_t copy, vm_prot_t *current,
    vm_prot_t *maximum, vm_inherit_t inheritance);
void *elftrans_mmap(void *at, size_t length, int prot, int flags, int fd, off_t offset);
int tty_ioctl(int fd, unsigned long request, void *argument, long *result);
long tty_end(int fd);
int tty_write_closed(int fd);
void tty_opened(int fd, const char *path, int no_ctty);
const char *tty_host_path(const char *guest, char *out);
void tty_guest_path(char *path, size_t size);

// ns.c
int ns_active(void);
void ns_fork_prepare(void);
void ns_fork_done(void);
const char *elftrans_tmp(void);
const char *elftrans_shm_dir(void);
long ns_path(int dirfd, const char *path, int nofollow, char *out);
long ns_rewrite(GuestRegs *r, long nr, unsigned which, char (*buffers)[PATH_MAX]);
long ns_openat2(int dirfd, const char *path, uint64_t flags, uint64_t resolve, char *out);
void ns_guest_name(char *path, size_t size);
int ns_fd_name(int fd, char *out, size_t size);
int ns_below_fd(int fd, const char *rest, char *out);
void ns_name_at(int dirfd, const char *path, char *out, size_t size);
long ns_getcwd(char *out, size_t size);
long ns_chdir(int fd, const char *path);
void ns_opened(int fd, const char *host);
void ns_forget_fd(int fd);
void ns_dup_fd(int fd, int newfd);
int ns_fd_path(int fd, char *out);
int ns_fd_stat(int fd, struct stat *st, int *rc);
int ns_fd_link(const char *path, char *out);
int ns_open_named(const char *host, int linux_flags);
uint32_t ns_uid(uint32_t host);
uint32_t ns_gid(uint32_t host);
int ns_host_id(int group, uint32_t *id);
int ns_groups_denied(void);
int ns_user(void);
uint32_t *ns_caps(void);
int ns_map_kind(const char *key);
long ns_map_open(int kind, int pid, int linux_flags);
long ns_map_write(int kind, const char *text);
void ns_map_forget(int fd);
void ns_map_text(int kind, char *out, size_t size);
int ns_write(int fd, const void *data, size_t n, long *result);
long ns_check(uint64_t flags);
long ns_enter(uint64_t flags);
int ns_pid(int pid);
int ns_host_pid(int pid);
int ns_parent_pid(void);
long ns_pids_in(long nr, GuestRegs *r, uint64_t *saved);
long ns_pids_out(long nr, GuestRegs *r, const uint64_t *saved, long result);
void ns_forked(uint64_t flags, pid_t child);
void *ns_share_fs(void);
void ns_shared_fs(void *page);
void ns_fs_changed(void);
void ns_take_fs(void *page);
unsigned ns_link(const char *name, char *out, size_t size);
int ns_hostname(char *out, size_t size);
char *ns_mounts(int numbered);
char *ns_exec_state(const char *exe);
void ns_exec(int leaving);
int ns_exec_restore(const char *state);
int ns_use_root(const char *dir);
int ns_root_program(const char *name, char *host);
const char *ns_exe(void);
long sys_unshare(GuestRegs *r);
long sys_setns(GuestRegs *r);
long sys_sethostname(GuestRegs *r);
long sys_mount(GuestRegs *r);
long sys_umount2(GuestRegs *r);
long sys_pivot_root(GuestRegs *r);
long sys_chroot(GuestRegs *r);

// process.c
long sys_set_ids(GuestRegs *r);
long sys_setgroups(GuestRegs *r);
long sys_priority(GuestRegs *r);
long sys_pidfd(GuestRegs *r);
long sys_sched(GuestRegs *r);
long sys_getcpu(GuestRegs *r);
long sys_capability(GuestRegs *r);
long sys_personality(GuestRegs *r);
long sys_memory(GuestRegs *r);
long sys_madvise(GuestRegs *r);
long sys_timer(GuestRegs *r);
void timers_fork_child(void);

// signals: Linux dispositions, masks and frames, delivered on the way back to the guest
extern __thread int guest_in_host;
int signals_install(void);
void *signals_thread_new(int tid, uint64_t mask);
int signals_thread_forget(void *thread);
void signals_thread_start(void *thread, uint64_t mask);
int signals_thread_exit(void);
void signals_raise(int sig);
const char *procfs_at(int fd, const char *path, char *out);
long memfd_create_file(const char *name, unsigned flags);
int memfd_path(int fd, const char *real, char *out, size_t size);
void procfs_dup(int fd, int newfd);
void procfs_close(int fd);
char *procnet_text(const char *name);
uint32_t procnet_inode(int fd);
void procpeer_end(void);
void procfs_cleanup(int ending);
void procfs_fork_prepare(void);
void procfs_fork_done(int child);
void elftrans_convert_fork_prepare(void);
void elftrans_convert_fork_done(int child);
int procpeer_pids(pid_t *out, int max);
int linux_status_flags(int native);
int signals_linux_code(int code);
int procfs_open(const char *path, int linux_flags, long *result);
void procfs_forget_regions(uint64_t lo, uint64_t hi);
void procpeer_start(void);
int signals_tids(int *out, int max);
int procpeer_route(const char *path, pid_t *pid, char *self_path, size_t size);
long procpeer_open(pid_t pid, const char *self_path, int linux_flags);
long procpeer_stat(pid_t pid, const char *self_path, int follow, struct stat *st);
long procpeer_readlink(pid_t pid, const char *self_path, char *buf, size_t size);
long procpeer_map(pid_t pid, int kind, const char *text);
long procpeer_signal(pid_t pid, int tid, int sig);
const char *procpeer_dir(void);
int procfs_dir_name(int fd, char *out);
long procpeer_memory(pid_t pid, int write, uint64_t remote, void *local, size_t n);
int procfs_readlink(const char *path, char *buf, size_t size, long *result);
struct stat;
int procfs_stat(const char *path, int follow, struct stat *st, long *result);
long procfs_sysinfo(void *out);
struct sockaddr;
struct sockaddr_storage;
int net_to_native(const void *guest, uint32_t length, struct sockaddr_storage *native, unsigned *native_length);
void net_to_linux(const struct sockaddr *native, unsigned native_length, void *guest, uint32_t *length);
void net_mark_seqpacket(int fd);
int net_is_seqpacket(int fd);
struct iovec;
ssize_t net_seq_send(int fd, const struct iovec *iov, int count, const void *control, unsigned control_len, int flags);
ssize_t net_seq_recv(int fd, const struct iovec *iov, int count, void *control, unsigned *control_len, int flags,
                     int *msg_flags, int want_real);
// Linux moves this much in one call at most and takes a larger count for it, Darwin refuses one over INT_MAX
#define MOST_BYTES 0x7ffff000ul
static inline size_t
guest_count(size_t n)
{
    return n > MOST_BYTES && n <= INT64_MAX ? MOST_BYTES : n;
}
const struct iovec *guest_iov(const struct iovec *iov, int *count, struct iovec *fewer);
void net_forget(int fd);
void net_pass_credentials(int fd, int on);
int net_passes_credentials(int fd);
long net_peer_credentials(int fd, int32_t *out);
long net_socket(int domain, int linux_type, int protocol);
long net_bind_connect(int fd, const void *address, uint32_t length, int connecting);
long net_accept(int fd, void *address, uint32_t *length, int linux_flags);
long net_name(int fd, void *address, uint32_t *length, int peer);
long net_sendto(int fd, const void *buf, size_t n, int linux_flags, const void *address, uint32_t length);
long net_sent(int fd, ssize_t sent, int linux_flags);
int net_datagram_size(int fd, int flags);
long net_recvfrom(int fd, void *buf, size_t n, int linux_flags, void *address, uint32_t *length);
int net_option(int level, int option, int *native_level, int *native_option);
int net_option_ignored(int level, int option);
long events_eventfd(unsigned initial, int flags);
void events_adopt(int fd);
long events_inotify(int flags);
void *events_inotify_of(int fd);
// how many inotify watches a process may have, each holds a descriptor
#define INOTIFY_WATCHES 512
void *inotify_new(int other);
void inotify_free(void *instance);
long inotify_add(void *instance, const char *path, uint32_t mask);
long inotify_remove(void *instance, int wd);
long inotify_read(int fd, void *buffer, size_t size);
void inotify_fork_child(void);
long sys_semaphore(GuestRegs *r);
long sys_segment(GuestRegs *r);
long sys_message(GuestRegs *r);
void sysv_fork_child(void);
void sysv_exec(int leaving);
void sysv_end(void);
void events_fork_prepare(void);
void events_fork_parent(void);
void events_fork_child(void);
int events_signal(int sig, int code, int pid, int uid);
char *events_exec_state(void);
void events_exec_restore(const char *state);
long events_pidfd_open(int pid, int flags);
int events_pidfd(int fd, int *ended);
enum { NETLINK_UEVENT = 15 };
long events_netlink(int flags, int protocol);
void *events_netlink_of(int fd);
int events_not_socket(int fd);
void *netlink_new(int out, int protocol);
int netlink_protocol(void *state);
long netlink_destination(void *state, const void *address, uint32_t length);
void netlink_free(void *state);
void netlink_bind(void *state, uint32_t pid, uint32_t groups);
long netlink_send(void *state, const struct iovec *iov, int count);
long netlink_option(void *state, int option, const void *value, size_t size);
void netlink_name(void *state, void *out, uint32_t *length);
void netlink_fork_child(void);
long events_signalfd(int fd, const void *mask, size_t size, int flags);
long events_timerfd_create(int clock, int flags);
long events_timerfd_settime(int fd, int flags, const void *value, void *old);
long events_timerfd_gettime(int fd, void *out);
long events_epoll_create(int flags);
long events_epoll_ctl(int epfd, int op, int fd, const void *event);
long events_epoll_wait(int epfd, void *out, int max, int64_t timeout_ns, const uint64_t *mask);
struct pollfd;
long events_poll(struct pollfd *fds, unsigned count, int64_t timeout_ns, const uint64_t *mask);
long events_select(int nfds, uint64_t *rd, uint64_t *wr, uint64_t *ex, int64_t timeout_ns, const uint64_t *mask);
void events_dup(int fd, int newfd);
int events_read(int fd, void *buf, size_t n, long *result);
int events_write(int fd, const void *buf, size_t n, long *result);
void events_close(int fd);
extern char guest_exe[];
extern const char *const *guest_argv;
extern int guest_argc;
void signals_fork_prepare(void);
void signals_fork_parent(void);
void signals_fork_child(int tid);
uint64_t signals_ignored(void);
void signals_inherit(uint64_t mask, uint64_t ignored);
void signals_clear_handlers(void);
int signals_linux_number(int native);
uint64_t signals_mask(void);
// a syscall's work that touches a bad guest pointer ends there with EFAULT (elftrans_fault). These two make that happen
// early, before a lock is taken
static inline void
guest_readable(const void *p, size_t n)
{
    (void)*(const volatile char *)p;
    (void)((const volatile char *)p)[n - 1];
}

// a write that changes nothing even when another thread writes there too. An or with 0 will not do, compilers drop it
static inline void
guest_touch(volatile char *p)
{
    char was = *p;

    __atomic_compare_exchange_n(p, &was, was, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static inline void
guest_writable(void *p, size_t n)
{
    guest_touch((volatile char *)p);
    guest_touch((volatile char *)p + n - 1);
}

// a guest's time in nanoseconds. What is longer than 146 years is that long: room to add the time of day without a wrap
#define LONGEST_NS (1ull << 62)
static inline uint64_t
guest_ns(int64_t seconds, int64_t nanoseconds)
{
    return seconds >= (int64_t)(LONGEST_NS / 1000000000) ? LONGEST_NS : (uint64_t)seconds * 1000000000ull + (uint64_t)nanoseconds;
}

int elftrans_fault(uintptr_t *pc, uintptr_t *sp);
int signals_pending(void);
void signals_trap(int native, siginfo_t *si, void *context);
void signals_deliver(GuestRegs *r);
void signals_sigsys(uint64_t call_addr, int nr);
long sys_rt_sigaction(GuestRegs *r);
long sys_rt_sigprocmask(GuestRegs *r);
long sys_rt_sigsuspend(GuestRegs *r);
long sys_rt_sigpending(GuestRegs *r);
long sys_rt_sigtimedwait(GuestRegs *r);
long sys_rt_sigqueueinfo(GuestRegs *r);
long signals_post_process(int sig, int code, const void *details, size_t size);
void signals_post_thread(int tid, int sig, int code, const void *details, size_t size);
long signals_post_peer(int tid, int sig, int pid, unsigned uid);
void signals_nudge_peer(int tid, int sig);
int signals_has_thread(int tid);
int signals_wake_begin(uint64_t mask);
void signals_wake_end(void);
long sys_pause(GuestRegs *r);
void signals_wait_mask(uint64_t mask);
sigset_t signals_wait_begin(void);
void signals_wait_end(void);
long sys_rt_sigreturn(GuestRegs *r);
long sys_sigaltstack(GuestRegs *r);
long sys_kill(GuestRegs *r);
long sys_tkill(GuestRegs *r);
long sys_tgkill(GuestRegs *r);

// signals.c: ELFTRANS_CRASHDUMP's register and stack dump
#ifdef __aarch64__
struct __darwin_arm_thread_state64;
void crash_dump(int code, void *address, const struct __darwin_arm_thread_state64 *s);
#else
struct __darwin_x86_thread_state64;
void crash_dump(int code, void *address, const struct __darwin_x86_thread_state64 *s);
#endif


#ifdef ELFTRANS_FEX
#ifdef __cplusplus
extern "C" {
#endif
void fex_set_fs_base(uint64_t base);
void fex_set_gs_base(uint64_t base);
uint64_t fex_get_gs_base(void);
_Noreturn void fex_exec_thread(const GuestRegs *regs, uint64_t tls);
void elftrans_dispatch(GuestRegs *r);
#ifdef __cplusplus
}
#endif
#endif

#endif
