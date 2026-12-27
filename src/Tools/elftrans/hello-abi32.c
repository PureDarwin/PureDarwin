// hello-abi32.c - what differs for a 32-bit Linux program: structures, thread pointers, signal frames, memory, exec
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// with program names as arguments it runs the first with the others: a chain through 32 and 64-bit builds
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/msg.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/timerfd.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

extern char **environ;
static int failed;

static void
check(int ok, const char *what)
{
    if (!ok)
        printf("FAIL %s (errno %d)\n", what, errno), failed++;
}

static __thread int own = 7;
static __thread char large[3000];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int total;

static void *
worker(void *argument)
{
    int n = (int)(intptr_t)argument;

    if (own != 7 || large[2999])
        return (void *)1;
    own = n, large[2999] = (char)n;
    for (int i = 0; i < 200; i++) {
        pthread_mutex_lock(&lock);
        total++;
        pthread_mutex_unlock(&lock);
        if (!(i % 50))
            sched_yield();
    }
    return (void *)(intptr_t)(own != n || large[2999] != (char)n);
}

static void
threads(void)
{
    int bad = 0;

    // more in all than there are at once: their segments are used again
    for (int round = 0; round < 20; round++) {
        pthread_t t[16];
        void *result;

        for (int i = 0; i < 16; i++)
            if (pthread_create(&t[i], NULL, worker, (void *)(intptr_t)(round * 16 + i + 100)))
                bad++, t[i] = 0;
        for (int i = 0; i < 16; i++)
            if (t[i])
                pthread_join(t[i], &result), bad += result != NULL;
    }
    check(!bad, "320 threads, each with its own thread locals");
    check(total == 320 * 200, "a mutex between them");
    check(own == 7, "the first thread's locals");
}

static sigjmp_buf back;
static volatile uintptr_t fault_at;
static volatile int fault_code, value, handled, vector_kept;

static void
on_fault(int sig, siginfo_t *si, void *uc)
{
    (void)sig, (void)uc;
    fault_at = (uintptr_t)si->si_addr, fault_code = si->si_code;
    siglongjmp(back, 1);
}

static void
on_value(int sig, siginfo_t *si, void *uc)
{
    (void)sig, (void)uc;
    value = si->si_value.sival_int;
}

#ifdef __i386__
static void
on_ill(int sig, siginfo_t *si, void *context)
{
    ucontext_t *uc = context;

    (void)sig, (void)si;
    // over the ud2, with a result in %eax and the x87 stack as it was
    uc->uc_mcontext.gregs[REG_EIP] += 2;
    uc->uc_mcontext.gregs[REG_EAX] = 0x1234;
    __asm__ volatile("fninit\n\tfldz\n\txorps %%xmm3, %%xmm3" ::: "xmm3");
    handled = (uc->uc_mcontext.gregs[REG_CS] & 0xffff) == 0x23 && uc->uc_mcontext.fpregs != NULL;
}
#endif

static void
signals(void)
{
    struct sigaction sa = { .sa_sigaction = on_fault, .sa_flags = SA_SIGINFO };

    sigaction(SIGSEGV, &sa, NULL);
    if (!sigsetjmp(back, 1))
        *(volatile int *)0x123 = 1;
    check(fault_at == 0x123 && fault_code == SEGV_MAPERR, "a fault's address and code");
    char *page = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (!sigsetjmp(back, 1))
        *(volatile char *)(page + 5) = 1;
    check(fault_at == (uintptr_t)page + 5 && fault_code == SEGV_ACCERR, "a write to a read-only page");
    munmap(page, 4096);
    signal(SIGSEGV, SIG_DFL);

    sa.sa_sigaction = on_value;
    sigaction(SIGRTMIN + 2, &sa, NULL);
    check(!sigqueue(getpid(), SIGRTMIN + 2, (union sigval){ .sival_int = 4711 }) && value == 4711, "sigqueue's value");
    value = 0;
    timer_t timer;
    struct sigevent event = { .sigev_notify = SIGEV_SIGNAL, .sigev_signo = SIGRTMIN + 2, .sigev_value.sival_int = 99 };
    struct itimerspec soon = { .it_value.tv_nsec = 20000000 };
    check(!timer_create(CLOCK_MONOTONIC, &event, &timer) && !timer_settime(timer, 0, &soon, NULL), "timer_create");
    for (int i = 0; i < 100 && !value; i++)
        usleep(10000);
    check(value == 99, "a timer's value");
    timer_delete(timer);
#ifdef __i386__
    double in = 1.25, out = 0;
    int result;
    sa.sa_sigaction = on_ill;
    sigaction(SIGILL, &sa, NULL);
    __asm__ volatile("fldl %2\n\tmovsd %2, %%xmm3\n\tud2\n\tfstpl %1\n\tucomisd %1, %%xmm3\n\tsete %b3" : "=a"(result),
        "=m"(out), "+m"(in), "=c"(vector_kept) :: "xmm3", "cc");
    check(handled && result == 0x1234, "a handler that changes the registers");
    check(out == in && (vector_kept & 1), "x87 and SSE state over a signal");
    // the call by number of a program that knows only the first form of sigaction
    struct { uint32_t handler, mask, flags, restorer; } old = {0}, first = { (uint32_t)on_ill, 0, 0, 0 };
    check(!syscall(67, SIGUSR1, &first, &old) && !old.handler, "the old sigaction");
    signal(SIGUSR1, SIG_DFL), signal(SIGILL, SIG_DFL);
#endif
}

static void
files(void)
{
    char path[] = "/tmp/abi32-XXXXXX", text[8] = {0};
    int fd = mkstemp(path);
    struct stat st;
    const off_t far = 5000000000LL;

    check(fd >= 0 && pwrite(fd, "far", 3, far) == 3 && pread(fd, text, 3, far) == 3 && !strcmp(text, "far"), "pwrite past 4 GB");
    check(!fstat(fd, &st) && st.st_size == far + 3 && S_ISREG(st.st_mode), "fstat's size");
    check(!stat(path, &st) && st.st_size == far + 3 && llabs((long long)st.st_mtime - time(NULL)) < 100, "stat's time");
    check(lseek(fd, -3, SEEK_END) == far, "lseek past 4 GB");
    char *map = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, far & ~4095LL);
    check(map != MAP_FAILED && !memcmp(map + (far & 4095), "far", 3), "mmap past 4 GB");
    struct flock range = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = far, .l_len = 10 };
    check(!fcntl(fd, F_SETLK, &range), "a lock past 4 GB");
    struct timespec times[2] = { { 1000, 5 }, { 2000, 7000 } };
    check(!futimens(fd, times) && !fstat(fd, &st) && st.st_mtim.tv_sec == 2000, "futimens");
    check(!ftruncate(fd, 10) && !fstat(fd, &st) && st.st_size == 10, "ftruncate");
    struct iovec v[2] = { { "ab", 2 }, { "cd", 2 } };
    check(pwritev(fd, v, 2, 0) == 4 && pread(fd, text, 4, 0) == 4 && !memcmp(text, "abcd", 4), "pwritev");
    close(fd), unlink(path);
    int n = 0;
    DIR *dir = opendir("/");
    for (struct dirent *d; dir && (d = readdir(dir));)
        n += d->d_name[0] != 0 && strlen(d->d_name) < 200;
    check(dir && n > 2, "readdir");
    if (dir)
        closedir(dir);
}

static void
sockets(void)
{
    int pair[2], pipes[2], got = -1;
    char byte = 'x', control[CMSG_SPACE(sizeof(int)) + CMSG_SPACE(sizeof(struct ucred))] = {0};
    struct iovec v = { &byte, 1 };
    struct msghdr m = { .msg_iov = &v, .msg_iovlen = 1, .msg_control = control, .msg_controllen = CMSG_SPACE(sizeof(int)) };

    check(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair) && !pipe(pipes), "socketpair");
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET, c->cmsg_type = SCM_RIGHTS, c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &pipes[1], sizeof(int));
    check(sendmsg(pair[0], &m, 0) == 1, "sendmsg with a descriptor");
    memset(control, 0, sizeof(control));
    m.msg_controllen = sizeof(control);
    check(recvmsg(pair[1], &m, 0) == 1 && (c = CMSG_FIRSTHDR(&m)) && c->cmsg_type == SCM_RIGHTS &&
        c->cmsg_len == CMSG_LEN(sizeof(int)), "recvmsg with a descriptor");
    if (c)
        memcpy(&got, CMSG_DATA(c), sizeof(int));
    check(got >= 0 && write(got, "y", 1) == 1 && read(pipes[0], &byte, 1) == 1 && byte == 'y', "the descriptor that came");
    struct timeval limit = { 0, 50000 }, back_limit = {0};
    socklen_t size = sizeof(back_limit);
    check(!setsockopt(pair[0], SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)) &&
        !getsockopt(pair[0], SOL_SOCKET, SO_RCVTIMEO, &back_limit, &size) && back_limit.tv_usec == 50000, "SO_RCVTIMEO");
    check(read(pair[0], &byte, 1) == -1 && errno == EAGAIN, "a read that times out");
    struct mmsghdr many[2] = {0};
    struct iovec parts[2] = { { "1", 1 }, { "22", 2 } };
    many[0].msg_hdr.msg_iov = &parts[0], many[0].msg_hdr.msg_iovlen = 1;
    many[1].msg_hdr.msg_iov = &parts[1], many[1].msg_hdr.msg_iovlen = 1;
    check(sendmmsg(pair[0], many, 2, 0) == 2 && many[1].msg_len == 2, "sendmmsg");
    close(pair[0]), close(pair[1]), close(pipes[0]), close(pipes[1]), close(got);
}

static long
elapsed_ms(const struct timespec *from)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)(now.tv_sec - from->tv_sec) * 1000 + (now.tv_nsec - from->tv_nsec) / 1000000;
}

static void
times(void)
{
    struct timespec start, wait = { 0, 30000000 };
    struct timeval tv = { 0, 30000 };
    fd_set set;
    int fds[2];

    clock_gettime(CLOCK_MONOTONIC, &start);
    nanosleep(&wait, NULL);
    check(elapsed_ms(&start) >= 29 && elapsed_ms(&start) < 2000, "nanosleep");
    check(!pipe(fds), "pipe");
    FD_ZERO(&set);
    FD_SET(fds[0], &set);
    check(select(fds[0] + 1, &set, NULL, NULL, &tv) == 0 && !FD_ISSET(fds[0], &set), "select that times out");
    write(fds[1], "a", 1);
    FD_SET(fds[0], &set);
    check(pselect(fds[0] + 1, &set, NULL, NULL, &wait, NULL) == 1 && FD_ISSET(fds[0], &set), "pselect");
    struct pollfd p = { fds[0], POLLIN, 0 };
    check(ppoll(&p, 1, &wait, NULL) == 1 && p.revents == POLLIN, "ppoll");
    int timer = timerfd_create(CLOCK_MONOTONIC, 0);
    struct itimerspec in = { .it_value.tv_nsec = 20000000 };
    uint64_t count = 0;
    check(timer >= 0 && !timerfd_settime(timer, 0, &in, NULL) && read(timer, &count, 8) == 8 && count == 1, "timerfd");
    struct timeval now;
    check(!gettimeofday(&now, NULL) && llabs((long long)now.tv_sec - time(NULL)) < 2, "gettimeofday");
    struct rusage usage;
    check(!getrusage(RUSAGE_SELF, &usage) && usage.ru_maxrss > 0, "getrusage");
    struct rlimit limit;
    check(!getrlimit(RLIMIT_NOFILE, &limit) && limit.rlim_cur > 16, "getrlimit");
    close(timer), close(fds[0]), close(fds[1]);
}

static void
memory(void)
{
    char *a = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    check(a != MAP_FAILED, "mmap");
    a[0] = 1, a[(1 << 20) - 1] = 2;
    char *b = mremap(a, 1 << 20, 8 << 20, MREMAP_MAYMOVE);
    check(b != MAP_FAILED && b[0] == 1 && b[(1 << 20) - 1] == 2 && !b[(8 << 20) - 1], "mremap that grows");
    b = mremap(b, 8 << 20, 4096, 0);
    check(b != MAP_FAILED && b[0] == 1 && !munmap(b, 4096), "mremap that shrinks");
    // more than 2 GB in all, given back each time
    int bad = 0;
    for (int i = 0; i < 40; i++) {
        void *p = mmap(NULL, 256 << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        bad += p == MAP_FAILED || munmap(p, 256 << 20);
    }
    check(!bad, "address space that is given back");
    check(mmap((void *)0x20000000, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == (void *)0x20000000 &&
        mmap((void *)0x20000000, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED &&
        errno == EEXIST, "MAP_FIXED_NOREPLACE");
    // the call itself, musl's sbrk refuses
    char *start = (char *)syscall(SYS_brk, 0);
    check((char *)syscall(SYS_brk, start + 100000) == start + 100000 && memset(start, 5, 100000) &&
        (char *)syscall(SYS_brk, start) == start, "brk");
    int id = shmget(IPC_PRIVATE, 10000, IPC_CREAT | 0600);
    char *s = shmat(id, NULL, 0), *t = shmat(id, NULL, 0);
    struct shmid_ds status;
    check(id >= 0 && s != (void *)-1 && t != (void *)-1 && (s[9000] = 'q', t[9000] == 'q'), "shmat");
    check(!shmctl(id, IPC_STAT, &status) && status.shm_segsz == 10000 && status.shm_nattch == 2, "shmctl");
    check(!shmdt(s) && !shmdt(t) && !shmctl(id, IPC_RMID, NULL), "shmdt");

    struct { long type; char text[8]; } out = { 5, "message" }, in = {0};
    struct msqid_ds queue;
    id = msgget(IPC_PRIVATE, IPC_CREAT | 0600);
    check(id >= 0 && !msgsnd(id, &out, 8, 0) && !msgctl(id, IPC_STAT, &queue) && queue.msg_qnum == 1, "msgsnd");
    check(msgrcv(id, &in, 8, 5, 0) == 8 && in.type == 5 && !strcmp(in.text, "message"), "msgrcv");
    msgctl(id, IPC_RMID, NULL);
    union { int val; struct semid_ds *buf; unsigned short *array; } semaphore = { .val = 3 };
    struct sembuf down = { 0, -2, 0 };
    id = semget(IPC_PRIVATE, 1, IPC_CREAT | 0600);
    check(id >= 0 && !semctl(id, 0, SETVAL, semaphore) && !semop(id, &down, 1) && semctl(id, 0, GETVAL) == 1, "semop");
    semctl(id, 0, IPC_RMID);
}

static void
children(void)
{
    int status;
    pid_t pid = fork();

    if (!pid) {
        pthread_t t;
        void *result = (void *)1;

        own = 7;
        pthread_create(&t, NULL, worker, (void *)5);
        pthread_join(t, &result);
        _exit(result ? 1 : 42);
    }
    check(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42, "a fork that makes a thread");
#ifdef __i386__
    // blocked or not, a fault ends it. A 64-bit guest has it over and over
    if (!(pid = fork())) {
        sigset_t all;

        setrlimit(RLIMIT_CORE, &(struct rlimit){ 0, 0 });
        sigfillset(&all);
        sigprocmask(SIG_BLOCK, &all, NULL);
        *(volatile int *)0 = 1;
        _exit(0);
    }
    check(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV, "a fault with signals blocked");
#endif
    siginfo_t info = {0};
    if (!(pid = fork()))
        _exit(9);
    check(!waitid(P_PID, (id_t)pid, &info, WEXITED) && info.si_pid == pid && info.si_status == 9, "waitid");
    struct rusage usage;
    if (!(pid = vfork()))
        _exit(3);
    check(wait4(pid, &status, 0, &usage) == pid && WEXITSTATUS(status) == 3, "vfork and wait4");
}

// a private mapping shows what is written to its file until the program writes to the page itself, Wine counts on it
static void
follows(void)
{
    int fd = (int)syscall(SYS_memfd_create, "follow", 0);
    check(fd >= 0 && !ftruncate(fd, 8192), "memfd");
    volatile char *file = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    volatile char *own = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    volatile char *read_only = mmap(NULL, 8192, PROT_READ, MAP_PRIVATE, fd, 0);

    file[0] = 1;
    check(!mprotect((void *)own, 8192, PROT_READ) && read_only[0] == 1, "a private mapping to read");
    file[0] = 2, file[4096] = 3;
    check(own[0] == 2 && own[4096] == 3 && read_only[0] == 2, "what is written to the file");
    check(!mprotect((void *)own, 8192, PROT_READ | PROT_WRITE), "mprotect");
    own[0] = 9;
    check(file[0] == 2 && own[0] == 9 && read_only[0] == 2, "a write of its own");
    check(!mprotect((void *)own, 8192, PROT_READ) && own[0] == 9, "its own page stays");
    check(!munmap((void *)read_only, 4096) && !mprotect((void *)(read_only + 4096), 4096, PROT_READ | PROT_WRITE), "half of it");
    read_only[4096] = 7;
    check(file[4096] == 3, "the other half is private");
    munmap((void *)file, 8192), munmap((void *)own, 8192), munmap((void *)(read_only + 4096), 4096);
    close(fd);

#ifdef __i386__
    // also when it may run, as in a program of Wine's without the no-execute flag
    fd = (int)syscall(SYS_memfd_create, "exec", 0);
    check(fd >= 0 && !ftruncate(fd, 4096), "memfd");
    file = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    own = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    read_only = mmap(NULL, 4096, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0);
    check(!own[0] && !read_only[0] && !mprotect((void *)own, 4096, PROT_READ | PROT_EXEC), "made executable");
    file[0] = (char)0xc3;
    check(own[0] == (char)0xc3 && read_only[0] == (char)0xc3, "an executable private mapping follows its file");
    ((void (*)(void))own)(), ((void (*)(void))read_only)();
    check(!mprotect((void *)own, 4096, PROT_READ | PROT_WRITE | PROT_EXEC), "writable as well");
    own[0] = 1;
    check(file[0] == (char)0xc3 && read_only[0] == (char)0xc3, "and private once it is written");
    munmap((void *)file, 4096), munmap((void *)own, 4096), munmap((void *)read_only, 4096);
    close(fd);
#endif

    // a game has hundreds of them
    enum { MANY = 300 };
    static volatile int *files[MANY], *views[MANY];
    int stale = 0;
    for (int i = 0; i < MANY; i++) {
        fd = (int)syscall(SYS_memfd_create, "many", 0);
        check(fd >= 0 && !ftruncate(fd, 4096), "memfd");
        files[i] = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        views[i] = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        stale += views[i][0];
    }
    for (int i = 0; i < MANY; i++)
        files[i][0] = i + 1;
    for (int i = 0; i < MANY; i++) {
        stale += views[i][0] != i + 1;
        munmap((void *)views[i], 4096), munmap((void *)files[i], 4096);
    }
    check(!stale, "many private mappings follow their files");
}

int
main(int argc, char **argv)
{
    if (argc > 1) {
        pid_t pid;
        int status = 0;

        // by spawn from an even place, by fork and exec from an odd one
        printf("%d-bit runs %s\n", (int)sizeof(void *) * 8, argv[1]);
        fflush(stdout);
        if (argc & 1)
            check(!posix_spawn(&pid, argv[1], NULL, NULL, argv + 1, environ), "posix_spawn");
        else if (!(pid = fork()))
            execv(argv[1], argv + 1), _exit(127);
        waitpid(pid, &status, 0);
        return failed || !WIFEXITED(status) ? 1 : WEXITSTATUS(status);
    }
    follows();
#ifdef __i386__
    // the arguments and the environment are one block of strings, which programs that rename themselves count on
    const char *next = argv[0];
    int in_order = 1;
    for (int i = 0; i < argc; i++)
        in_order &= argv[i] == next, next = argv[i] + strlen(argv[i]) + 1;
    for (int i = 0; environ[i]; i++)
        in_order &= environ[i] == next, next = environ[i] + strlen(environ[i]) + 1;
    check(in_order, "the order of the strings on the stack");
#endif
    threads();
    signals();
    files();
    sockets();
    times();
    memory();
    children();
    printf("%d-bit abi tests %s\n", (int)sizeof(void *) * 8, failed ? "FAILED" : "passed");
    return failed != 0;
}
