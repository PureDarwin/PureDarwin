// hello-ns.c - user and mount namespaces, run the same on Linux and through elftrans
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

static int failed, at_line;
#define CHECK(c) do { at_line = __LINE__; if (!(c)) { failed++; printf("line %d: %s (errno %d)\n", __LINE__, #c, errno); } } while (0)
#define FAILS(c, e) do { errno = 0; long rc_ = (long)(c); if (rc_ != -1 || errno != (e)) { failed++; \
    printf("line %d: %s gave %ld errno %d, not %d\n", __LINE__, #c, rc_, errno, (e)); } } while (0)

static int
put(const char *path, const char *text)
{
    int fd = open(path, O_RDWR | O_CLOEXEC), n;

    if (fd < 0)
        return -1;
    n = (int)write(fd, text, strlen(text));
    int error = errno;
    close(fd);
    errno = error;
    return n == (int)strlen(text) ? 0 : -1;
}

static int
make(const char *path, const char *text)
{
    int fd = open(path, O_CREAT | O_WRONLY | O_EXCL, 0644);

    if (fd < 0)
        return -1;
    CHECK(write(fd, text, strlen(text)) == (ssize_t)strlen(text));
    return close(fd);
}

static const char *
get(const char *path)
{
    static char text[65536];
    int fd = open(path, O_RDONLY);
    ssize_t n, all = 0;

    *text = 0;
    if (fd < 0)
        return "(none)";
    while ((n = read(fd, text + all, sizeof(text) - 1 - (size_t)all)) > 0)
        all += n;
    text[all] = 0;
    close(fd);
    return text;
}

static const char *
link_of(const char *path)
{
    static char text[4096];
    ssize_t n = readlink(path, text, sizeof(text) - 1);

    text[n < 0 ? 0 : n] = 0;
    return text;
}

static const char *
fd_name(int fd)
{
    char path[64];

    snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    return link_of(path);
}

// what the program sees after an exec, in the container
static int
second(void)
{
    char cwd[256];

    CHECK(getcwd(cwd, sizeof(cwd)) && !strcmp(cwd, "/data"));
    CHECK(!strcmp(link_of("/proc/self/exe"), "/prog"));
    CHECK(!strcmp(get("/data/file"), "hello"));
    CHECK(!strcmp(get("file"), "hello"));
    CHECK(getuid() == 1234 && getgid() == 4321);
    FAILS(open("/ro/new", O_CREAT | O_WRONLY, 0644), EROFS);
    struct utsname u;
    CHECK(!uname(&u) && !strcmp(u.nodename, "inside"));
    // a script whose interpreter is only there in the container
    pid_t pid = fork();
    if (!pid) {
        execl("/data/script", "script", "x", (char *)NULL);
        _exit(99);
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 7);
    CHECK(chdir("/") == 0 && access("oldroot", F_OK) == -1);
    return failed;
}

static void
inside(uid_t uid, gid_t gid)
{
    char text[256], cwd[256];
    struct stat a, b;
    int fd, fd2;

    CHECK(getuid() == 65534 && getgid() == 65534);
    FAILS(put("/proc/self/uid_map", "0 77777 1\n"), EPERM);
    snprintf(text, sizeof(text), "0 %u 1\n", uid);
    CHECK(!put("/proc/self/uid_map", text));
    CHECK(!put("/proc/self/setgroups", "deny\n"));
    snprintf(text, sizeof(text), "0 %u 1\n", gid);
    CHECK(!put("/proc/self/gid_map", text));
    FAILS(put("/proc/self/uid_map", "0 0 1\n"), EPERM);
    CHECK(!getuid() && !geteuid() && !getgid());
    FAILS(setuid(55), EINVAL);
    CHECK(!strcmp(get("/proc/self/setgroups"), "deny\n"));
    CHECK(!strncmp(link_of("/proc/self/ns/mnt"), "mnt:[", 5));
    CHECK(!stat("/proc/self/ns/user", &a) && S_ISREG(a.st_mode));

    CHECK(!mount(NULL, "/", NULL, MS_REC | MS_SLAVE, NULL));
    CHECK(!mount("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV, NULL));
    CHECK(!stat("/tmp", &a) && (a.st_mode & 07777) == 01777 && a.st_uid == 0);
    CHECK(access("/tmp/hello-ns", F_OK) == -1);
    CHECK(!chdir("/tmp"));
    CHECK(!mkdir("newroot", 0755) && !mkdir("oldroot", 0755));
    FAILS(syscall(SYS_pivot_root, "newroot", "newroot"), EINVAL);
    CHECK(!mount("newroot", "newroot", NULL, MS_BIND | MS_REC, NULL));
    CHECK(!syscall(SYS_pivot_root, "/tmp", "oldroot"));
    CHECK(!chdir("/"));
    CHECK(!stat("/oldroot/proc", &a) && !stat("/newroot", &b));
    CHECK(access("/usr", F_OK) == -1 && errno == ENOENT);
    CHECK(!mkdir("/proc", 0755));
    CHECK(!mount("oldroot/proc", "proc", NULL, MS_BIND | MS_REC, NULL));
    // two views of the same /proc: a descriptor keeps the one it was opened by
    CHECK((fd = open("/oldroot", O_PATH | O_CLOEXEC)) >= 0 && (fd2 = openat(fd, "proc", O_PATH | O_CLOEXEC)) >= 0);
    CHECK(!strcmp(fd_name(fd2), "/oldroot/proc"));
    close(fd2);
    close(fd);
    CHECK(!strcmp(link_of("/proc/self/cwd"), "/"));

    // directories, a file and a device, bound through descriptors
    CHECK((fd = open("/oldroot/tmp/hello-ns/dir", O_PATH | O_CLOEXEC)) >= 0);
    CHECK(!strcmp(fd_name(fd), "/oldroot/tmp/hello-ns/dir"));
    CHECK((fd2 = open("/newroot", O_PATH | O_CLOEXEC)) >= 0);
    CHECK(!mkdirat(fd2, "data", 0755) && !mkdirat(fd2, "ro", 0755) && !mkdirat(fd2, "dev", 0755) && !mkdirat(fd2, "proc", 0755));
    close(fd2);
    CHECK((fd2 = open("/newroot/data", O_PATH | O_CLOEXEC | O_NOFOLLOW)) >= 0);
    CHECK(!strcmp(fd_name(fd2), "/newroot/data"));
    char from[64], to[64];
    snprintf(from, sizeof(from), "/proc/self/fd/%d", fd), snprintf(to, sizeof(to), "/proc/self/fd/%d", fd2);
    CHECK(!mount(from, to, NULL, MS_BIND | MS_REC, NULL));
    CHECK(!mount(from, "/newroot/ro", NULL, MS_BIND | MS_REC, NULL));
    CHECK(!mount("none", "/newroot/ro", NULL, MS_BIND | MS_REMOUNT | MS_RDONLY | MS_NOSUID, NULL));
    FAILS(mount("none", "/newroot/ro/sub", NULL, MS_BIND | MS_REMOUNT | MS_RDONLY, NULL), EINVAL);
    close(fd), close(fd2);
    CHECK(strstr(get("/proc/self/mountinfo"), " /newroot/ro ro,") != NULL);
    CHECK(!mount("proc", "/newroot/proc", "proc", MS_NOSUID, NULL));
    CHECK(!make("/newroot/dev/null", ""));
    CHECK(!mount("/oldroot/dev/null", "/newroot/dev/null", NULL, MS_BIND, NULL));
    CHECK((fd = open("/newroot/dev/null", O_RDWR)) >= 0 && write(fd, "x", 1) == 1 && !read(fd, text, 1));
    close(fd);
    CHECK(!make("/newroot/prog", ""));
    CHECK(!mount("/oldroot/tmp/hello-ns/prog", "/newroot/prog", NULL, MS_BIND, NULL));
    FAILS(mount("/oldroot/dev/null", "/newroot/data", NULL, MS_BIND, NULL), ENOTDIR);
    // an unix socket, which O_PATH opens and nothing else does
    CHECK(!make("/newroot/sock", ""));
    CHECK((fd = open("/oldroot/tmp/hello-ns/sock", O_PATH | O_CLOEXEC)) >= 0);
    CHECK(!fstat(fd, &a) && S_ISSOCK(a.st_mode));
    snprintf(from, sizeof(from), "/proc/self/fd/%d", fd);
    CHECK(!mount(from, "/newroot/sock", NULL, MS_BIND, NULL));
    close(fd);

    CHECK(!strcmp(get("/newroot/data/file"), "hello"));
    CHECK(!make("/newroot/data/made", "m"));
    CHECK(!strcmp(get("/newroot/ro/made"), "m"));
    FAILS(open("/newroot/ro/made", O_WRONLY), EROFS);
    FAILS(unlink("/newroot/ro/made"), EROFS);
    FAILS(mkdir("/newroot/ro/more", 0755), EROFS);
    FAILS(mkdir("/newroot/ro/sub", 0755), EEXIST);
    FAILS(rename("/newroot/ro/made", "/newroot/data/x"), EXDEV);
    CHECK(!unlink("/newroot/data/made"));

    // the old root goes, then the new one takes its place
    CHECK(!mount("oldroot", "oldroot", NULL, MS_REC | MS_PRIVATE, NULL));
    FAILS(umount2("oldroot", 0), EBUSY);
    CHECK(!umount2("oldroot", MNT_DETACH));
    CHECK(!stat("/oldroot", &a) && access("/oldroot/usr", F_OK) == -1);
    CHECK((fd = open("/", O_DIRECTORY | O_RDONLY)) >= 0);
    CHECK(!chdir("/newroot"));
    CHECK(!syscall(SYS_pivot_root, ".", "."));
    CHECK(!fchdir(fd));
    CHECK(!umount2(".", MNT_DETACH));
    CHECK(!chdir("/"));
    close(fd);
    CHECK(getcwd(cwd, sizeof(cwd)) && !strcmp(cwd, "/"));
    CHECK(access("/newroot", F_OK) == -1 && access("/data/file", F_OK) == 0);
    CHECK(!chdir("..") && getcwd(cwd, sizeof(cwd)) && !strcmp(cwd, "/"));
    CHECK(access("/../../data", F_OK) == 0);

    // links are followed inside of the root
    CHECK(!symlink("/data/file", "/abs") && !symlink("../../data", "/dev/up") && !symlink("/proc/self/fd", "/dev/fd"));
    CHECK(!strcmp(get("/abs"), "hello") && !strcmp(get("/dev/up/file"), "hello"));
    CHECK(!strcmp(link_of("/abs"), "/data/file"));
    CHECK(!lstat("/abs", &a) && S_ISLNK(a.st_mode) && !stat("/abs", &a) && S_ISREG(a.st_mode));
    CHECK((fd = open("/data/file", O_RDONLY)) >= 0);
    CHECK(!strcmp(fd_name(fd), "/data/file"));
    snprintf(from, sizeof(from), "/dev/fd/%d", fd);
    CHECK(!strcmp(get(from), "hello"));
    close(fd);
    CHECK(!strcmp(get("/proc/self/root/data/file"), "hello") && !strcmp(get("/proc/self/cwd/abs"), "hello"));
    CHECK((fd = open("/data", O_RDONLY | O_DIRECTORY)) >= 0 && !faccessat(fd, "../abs", F_OK, 0) && !fstatat(fd, "file", &a, 0));
    FAILS(openat(fd, "nothing/file", O_RDONLY), ENOENT);
    FAILS(openat(fd, "file/file", O_RDONLY), ENOTDIR);
    close(fd);

    // of a file with two names the one it was opened by
    CHECK(!make("/data/one", "1") && !link("/data/one", "/data/two"));
    CHECK((fd = open("/data/one", O_RDONLY)) >= 0 && (fd2 = open("/data/two", O_PATH)) >= 0);
    CHECK(!strcmp(fd_name(fd), "/data/one"));
    CHECK(!strcmp(fd_name(fd2), "/data/two"));
    close(fd), close(fd2);
    CHECK(!unlink("/data/one") && !unlink("/data/two"));

    // an open link, and what is below an open directory
    CHECK((fd = open("/abs", O_PATH | O_NOFOLLOW)) >= 0 && readlinkat(fd, "", text, sizeof(text)) == 10);
    CHECK(!memcmp(text, "/data/file", 10));
    close(fd);
    CHECK((fd = open("/data", O_PATH)) >= 0);
    FAILS(readlinkat(fd, "", text, sizeof(text)), ENOENT);
    snprintf(from, sizeof(from), "/proc/self/fd/%d/file", fd);
    CHECK(!strcmp(get(from), "hello"));
    close(fd);

    // the host's service is reached through the bound socket
    struct sockaddr_un un = { .sun_family = AF_UNIX, .sun_path = "/sock" };
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(!connect(s, (struct sockaddr *)&un, sizeof(un)));
    close(s);
    s = socket(AF_UNIX, SOCK_STREAM, 0);
    strcpy(un.sun_path, "/data/own");
    CHECK(!bind(s, (struct sockaddr *)&un, sizeof(un)));
    socklen_t length = sizeof(un);
    memset(&un, 0, sizeof(un));
    CHECK(!getsockname(s, (struct sockaddr *)&un, &length) && !strcmp(un.sun_path, "/data/own"));
    CHECK(!unlink("/data/own"));
    close(s);

    // what a child mounts is there for all of the namespace, over an exec too
    int status;
    CHECK(!mkdir("/late", 0755));
    pid_t pid = fork();
    if (!pid) {
        execl("/prog", "prog", "--mount", (char *)NULL);
        _exit(99);
    }
    CHECK(waitpid(pid, &status, 0) == pid && !status);
    CHECK(!strcmp(get("/late/f"), "late") && !umount("/late") && access("/late/f", F_OK) == -1);

    CHECK(!mkdir("/jail", 0755) && !mkdir("/jail/in", 0755) && !make("/jail/in/f", "j"));
    pid = fork();
    if (!pid) {
        failed = 0;
        CHECK(!chroot("/jail") && !chdir("/") && !strcmp(get("/in/f"), "j"));
        CHECK(access("/data", F_OK) == -1 && access("/../data", F_OK) == -1);
        CHECK(getcwd(cwd, sizeof(cwd)) && !strcmp(cwd, "/"));
        fflush(stdout);
        _exit(failed);
    }
    CHECK(waitpid(pid, &status, 0) == pid && !status);

    CHECK(!sethostname("inside", 6));
    CHECK(!make("/data/script", "#!/prog --script\n") && !chmod("/data/script", 0755));
    CHECK(!chdir("/data"));
    CHECK(!unshare(CLONE_NEWUSER));
    CHECK(!put("/proc/self/uid_map", "1234 0 1\n") && !put("/proc/self/gid_map", "4321 0 1\n"));
    CHECK(getuid() == 1234 && getgid() == 4321);
    fflush(stdout);
    if (failed)
        _exit(1);
    execl("/prog", "prog", "--second", (char *)NULL);
    printf("no exec, errno %d\n", errno);
    fflush(stdout);
    _exit(1);
}

int
main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--script"))
        return argc == 4 && !strcmp(argv[2], "/data/script") && !strcmp(argv[3], "x") ? 7 : 8;
    if (argc > 1 && !strcmp(argv[1], "--mount"))
        return mount("tmpfs", "/late", "tmpfs", 0, NULL) || make("/late/f", "late");
    if (argc > 1 && !strcmp(argv[1], "--second"))
        return second();

    uid_t uid = getuid();
    gid_t gid = getgid();
    struct sockaddr_un un = { .sun_family = AF_UNIX, .sun_path = "/tmp/hello-ns/sock" };
    int s = socket(AF_UNIX, SOCK_STREAM, 0), status, go[2];
    char text[4200], c;

    if (system("rm -rf /tmp/hello-ns; mkdir -p /tmp/hello-ns/dir/sub; printf hello > /tmp/hello-ns/dir/file"))
        return 2;
    snprintf(text, sizeof(text), "cp '%s' /tmp/hello-ns/prog", link_of("/proc/self/exe"));
    if (system(text))
        return 2;
    CHECK(!bind(s, (struct sockaddr *)&un, sizeof(un)) && !listen(s, 4));
    FAILS(mount("tmpfs", "/tmp", "tmpfs", 0, NULL), EPERM);
    fflush(stdout);
    pid_t pid = fork();
    if (!pid) {
        // proc can only be mounted by a process of the new pid namespace, which is the next one made
        CHECK(!unshare(CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWUTS | CLONE_NEWPID));
        if (!(pid = fork()))
            inside(uid, gid);
        CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
        _exit(WEXITSTATUS(status));
    }
    CHECK(waitpid(pid, &status, 0) == pid && !status);
    // the parent has none of it
    CHECK(getuid() == uid && access("/tmp/hello-ns/dir/file", F_OK) == 0 && access("/data", F_OK) == -1);

    // a clone with namespaces, whose ids the parent writes
    int dir;
    CHECK(!pipe(go));
    fflush(stdout);
    pid = (pid_t)syscall(SYS_clone, CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID | SIGCHLD, NULL, NULL, NULL, NULL);
    if (!pid) {
        failed = 0;
        close(go[1]);
        CHECK(read(go[0], &c, 1) == 0 && getuid() == 5 && geteuid() == 5);
        // the parent has looked at this process's /proc: no descriptor made after that is taken for one of it
        for (int i = 0; i < 12; i++)
            CHECK((dir = open("/tmp/hello-ns", O_PATH | O_DIRECTORY)) >= 0 && !faccessat(dup(dir), "dir", F_OK, 0));
        fflush(stdout);
        _exit(failed);
    }
    CHECK(pid > 0);
    snprintf(text, sizeof(text), "/proc/%d/ns/user", pid);
    CHECK(strlen(link_of(text)) > 7 && strcmp(link_of(text), get("/proc/self/ns/user")));
    char map[64];
    snprintf(text, sizeof(text), "/proc/%d/uid_map", pid), snprintf(map, sizeof(map), "5 %u 1\n", uid);
    CHECK(!put(text, map));
    snprintf(text, sizeof(text), "/proc/%d/ns", pid);
    CHECK((dir = open(text, O_PATH)) >= 0 && readlinkat(dir, "mnt", map, sizeof(map)) > 5);
    close(dir);
    close(go[1]);
    CHECK(waitpid(pid, &status, 0) == pid && !status);
    CHECK(!system("rm -rf /tmp/hello-ns"));
    printf(failed ? "hello-ns: %d failed\n" : "hello-ns: all right\n", failed);
    return failed != 0;
}
