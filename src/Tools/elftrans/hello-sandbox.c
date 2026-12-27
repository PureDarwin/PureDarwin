// hello-sandbox.c - pid namespaces and the steps of a browser's sandbox, run the same on Linux and through elftrans
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

static int failed;
#define CHECK(c) do { if (!(c)) { failed++; printf("line %d: %s (errno %d)\n", __LINE__, #c, errno); fflush(stdout); } } while (0)

static int
put(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC), n = fd < 0 ? -1 : (int)write(fd, text, strlen(text));

    if (fd >= 0)
        close(fd);
    return n == (int)strlen(text) ? 0 : -1;
}

static int
maps(unsigned uid, unsigned gid)
{
    char u[40], g[40];

    snprintf(u, sizeof(u), "%u %u 1\n", uid, uid), snprintf(g, sizeof(g), "%u %u 1\n", gid, gid);
    return put("/proc/self/setgroups", "deny") | put("/proc/self/gid_map", g) | put("/proc/self/uid_map", u);
}

static pid_t tid(void) { return (pid_t)syscall(SYS_gettid); }
static pid_t new_pid(int flags) { return (pid_t)syscall(SYS_clone, flags | SIGCHLD, NULL, NULL, NULL, NULL); }

static int
status_of(pid_t pid)
{
    int status = -1;

    return pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// one message and who sent it
static pid_t
sender(int fd, const char *want)
{
    char data[64], control[CMSG_SPACE(sizeof(struct ucred))];
    struct iovec v = { data, sizeof(data) };
    struct msghdr m = { .msg_iov = &v, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof(control) };
    ssize_t n = recvmsg(fd, &m, 0);
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);

    if (n != (ssize_t)strlen(want) || memcmp(data, want, (size_t)n) || !c || c->cmsg_type != SCM_CREDENTIALS)
        return -1;
    return ((struct ucred *)(void *)CMSG_DATA(c))->pid;
}

static void
to_fdinfo(void)
{
    _exit(chroot("/proc/self/fdinfo/") || chdir("/") ? 1 : 0);
}

// clone with a stack and a thread pointer, which C libraries keep to themselves
static long
clone_onto(long flags, void *stack, void *tls, void (*run)(void))
{
#ifdef __aarch64__
    register long x8 __asm__("x8") = SYS_clone, x0 __asm__("x0") = flags, x2 __asm__("x2") = 0, x4 __asm__("x4") = 0;
    register void *x1 __asm__("x1") = stack, *x3 __asm__("x3") = tls;
    __asm__ volatile("svc #0\n cbnz x0, 1f\n blr %6\n1:" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(run)
        : "memory", "cc", "x30");
    return x0;
#else
    register void *r8 __asm__("r8") = tls;
    register long r10 __asm__("r10") = 0;
    long result;
    __asm__ volatile("syscall\n test %%rax, %%rax\n jnz 1f\n call *%5\n1:" : "=a"(result)
        : "0"(SYS_clone), "D"(flags), "S"(stack), "d"(0L), "r"(run), "r"(r10), "r"(r8) : "rcx", "r11", "memory", "cc");
    return result;
#endif
}

static int
open_directories(int proc)
{
    int self = openat(proc, "self/fd/", O_DIRECTORY | O_RDONLY | O_CLOEXEC), found = 0, seen = 0;
    DIR *d = self < 0 ? NULL : fdopendir(self);
    struct dirent *e;

    while (d && (e = readdir(d))) {
        struct stat st;

        if (e->d_name[0] == '.' || atoi(e->d_name) == proc || atoi(e->d_name) == self)
            continue;
        seen++;
        CHECK(!fstatat(self, e->d_name, &st, 0));
        found += S_ISDIR(st.st_mode);
    }
    CHECK(seen > 2);
    if (d)
        closedir(d);
    return found;
}

static volatile sig_atomic_t from = -1;
static void note(int sig, siginfo_t *info, void *context) { (void)sig, (void)context; from = info->si_pid; }

// the process that starts a browser's pages: 1 of its namespace, in an empty root directory
static int
zygote(int fd)
{
    unsigned uid = getuid(), gid = getgid();
    int proc = open("/proc", O_DIRECTORY | O_RDONLY | O_CLOEXEC), status;
    char text[64] = "";
    struct stat st;

    failed = 0;
    CHECK(getpid() == 1 && tid() == 1 && getppid() == 0);
    CHECK(!kill(1, 0) && syscall(SYS_tgkill, 1, 1, 0) == 0);
    CHECK(send(fd, "boot", 4, 0) == 4);
    struct sigaction sa = { .sa_sigaction = note, .sa_flags = SA_SIGINFO | SA_RESTART }, old;
    CHECK(!sigaction(SIGUSR1, &sa, &old) && !raise(SIGUSR1) && from == 1);
    from = -1;
    CHECK(!kill(1, SIGUSR1) && from == 1);
    // its children have numbers of their own and see it as 1
    pid_t pid = fork();
    if (!pid) {
        CHECK(getpid() > 1 && tid() == getpid() && getppid() == 1 && !kill(getppid(), SIGUSR1));
        _exit(failed);
    }
    CHECK(status_of(pid) == 0 && from == pid);
    CHECK(!fstatat(proc, "self/task/", &st, 0) && st.st_nlink == 3);

    CHECK(!unshare(CLONE_NEWUSER) && !maps(uid, gid) && getuid() == uid && getgid() == gid);
    CHECK(!stat("/proc", &st));
    // the directory of a process that ends right away
    static char stack[65536] __attribute__((aligned(16))), tls[16384] __attribute__((aligned(16)));
    memcpy(tls, (const char *)__builtin_thread_pointer(), 128);
    *(void **)(void *)tls = tls;
    pid = (pid_t)clone_onto(CLONE_FS | CLONE_VM | CLONE_VFORK | CLONE_SETTLS | SIGCHLD, stack + sizeof(stack), tls, to_fdinfo);
    CHECK(pid > 0 && waitpid(pid, &status, 0) == pid && !status);
    CHECK(stat("/proc", &st) == -1 && open("/", O_CREAT | O_RDWR, 0600) == -1 && open("/x", O_CREAT | O_RDWR, 0600) == -1);
    CHECK(!open_directories(proc));

    // the main process and its reaper, then a page with a namespace of its own
    int pair[2];
    CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
    fflush(stdout);
    if (!(pid = fork())) {
        CHECK(getpid() > 1 && getppid() == 1 && send(fd, "hello", 5, 0) == 5);
        pid_t page = new_pid(CLONE_NEWPID);
        if (!page) {
            CHECK(getpid() == 1 && tid() == 1 && getppid() == 0 && send(fd, "page", 4, 0) == 4);
            struct rlimit data, again;
            CHECK(!getrlimit(RLIMIT_DATA, &data));
            data.rlim_cur = data.rlim_max = (rlim_t)1 << 34;
            CHECK(!setrlimit(RLIMIT_DATA, &data) && !getrlimit(RLIMIT_DATA, &again) && again.rlim_cur == data.rlim_cur);
            CHECK(!open_directories(proc));
            CHECK(recv(pair[0], text, 1, 0) == 1);
            _exit(failed);
        }
        CHECK(page > 1);
        snprintf(text, sizeof(text), "%d", page);
        CHECK(recv(fd, text, 1, 0) == 1 && send(pair[1], "x", 1, 0) == 1 && status_of(page) == 0);
        _exit(failed);
    }
    CHECK(status_of(pid) == 0 && waitpid(-1, NULL, 0) == -1 && errno == ECHILD);
    fflush(stdout);
    return failed;
}

int
main(int argc, char **argv)
{
    int fds[2], on = 1;
    unsigned uid = getuid(), gid = getgid();

    if (argc > 2 && !strcmp(argv[1], "--zygote"))
        return zygote(atoi(argv[2]));
    // can there be a user namespace inside of one
    fflush(stdout);
    pid_t pid = new_pid(CLONE_NEWUSER);
    if (!pid)
        _exit(maps(uid, gid) || unshare(CLONE_NEWUSER) ? 1 : 0);
    CHECK(status_of(pid) == 0);

    int flags = CLONE_NEWUSER | CLONE_NEWPID | (access("/proc/self/ns/net", F_OK) ? 0 : CLONE_NEWNET);
    CHECK(!access("/proc/self/ns/user", F_OK) && !access("/proc/self/ns/pid", F_OK));
    CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fds) && !setsockopt(fds[0], SOL_SOCKET, SO_PASSCRED, &on, sizeof(on)));
    int32_t child_tid = -1;
    pid = (pid_t)syscall(SYS_clone, flags | CLONE_CHILD_SETTID | SIGCHLD, NULL, NULL, &child_tid, NULL);
    if (!pid) {
        char number[12];

        CHECK(child_tid == 1 && getpid() == 1 && !maps(uid, gid));
        fflush(stdout);
        close(fds[0]);
        snprintf(number, sizeof(number), "%d", fds[1]);
        execl("/proc/self/exe", argv[0], "--zygote", number, (char *)NULL);
        _exit(99);
    }
    CHECK(pid > 1);
    close(fds[1]);
    if (pid > 0) {
        pid_t boot = sender(fds[0], "boot"), hello = sender(fds[0], "hello"), page = sender(fds[0], "page");

        CHECK(boot == pid && hello > 1 && hello != pid && page > 1 && page != hello && page != getpid());
        CHECK(!kill(page, 0) && send(fds[0], "g", 1, 0) == 1);
        CHECK(status_of(pid) == 0);
    }

    // unshare: the next child is the first of the namespace, the one after it is not
    if (!(pid = fork())) {
        int hold[2];
        CHECK(!unshare(CLONE_NEWUSER | CLONE_NEWPID) && getpid() > 1 && !pipe(hold));
        pid_t first = fork();
        if (!first) {
            char c;
            close(hold[1]);
            _exit(getpid() != 1 || getppid() != 0 || read(hold[0], &c, 1) != 0);
        }
        pid_t second = fork();
        if (!second)
            _exit(getpid() == 1 || kill(1, 0));
        CHECK(status_of(second) == 0);
        close(hold[1]);
        CHECK(status_of(first) == 0);
        _exit(failed);
    }
    CHECK(status_of(pid) == 0);
    printf(failed ? "hello-sandbox: %d failed\n" : "hello-sandbox: all right\n", failed);
    return failed != 0;
}
