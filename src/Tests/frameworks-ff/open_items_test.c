// open_items_test.c - who can receive, send and lose a private address that LaunchServices hands to an app
// Run as root it also checks another user. The addresses here are made up
#include <CoreServices/OpenItems.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
extern kern_return_t bootstrap_register2(mach_port_t bp, char *name, mach_port_t port, uint64_t flags);
extern kern_return_t bootstrap_look_up2(mach_port_t bp, const char *name, mach_port_t *port, pid_t pid, uint64_t flags);

#define SERVICE "org.puredarwin.open-items"
#define ADDRESS "pdtest:/?code=made-up"

static const char *self;
static int failures;

static void check(const char *what, int good)
{
    printf("%s %s\n", good ? "ok  " : "FAIL", what);
    failures += !good;
}

// the receiving app. It tells its parent on fd 3 what it was given
static Boolean takes(CFArrayRef items)
{
    return CFStringCompare(CFArrayGetValueAtIndex(items, 0), CFSTR("pdno:"), 0) != kCFCompareEqualTo;
}

static void opened(CFArrayRef items)
{
    char text[256] = "";
    CFStringGetCString(CFArrayGetValueAtIndex(items, 0), text, sizeof(text), kCFStringEncodingUTF8);
    dprintf(3, "%s\n", text);
}

static int app(void)
{
    _LSListenForItems(takes, opened, NULL);
    dprintf(3, "ready\n");
    CFRunLoopRun();
    return 0;
}

// a program that puts another process's port under its own pid
static int impostor(pid_t other)
{
    mach_port_t port = MACH_PORT_NULL;
    kern_return_t kr = bootstrap_look_up2(bootstrap_port, SERVICE, &port, other, 1);

    if (kr == KERN_SUCCESS)
        kr = bootstrap_register2(bootstrap_port, SERVICE, port, 1);
    dprintf(3, kr == KERN_SUCCESS ? "ready\n" : "no port\n");
    pause();
    return 0;
}

static CFArrayRef list(const char *address)
{
    CFURLRef url = CFURLCreateWithBytes(NULL, (const UInt8 *)address, strlen(address), kCFStringEncodingUTF8, NULL);
    CFArrayRef urls = CFArrayCreate(NULL, (const void **)&url, 1, &kCFTypeArrayCallBacks);
    CFRelease(url);
    return urls;
}

static int sendTo(pid_t pid, const char *address)
{
    CFArrayRef urls = list(address);
    OSStatus status = _LSGiveItems(pid, urls);
    CFRelease(urls);
    return status;
}

static pid_t start(const char *mode, const char *argument, int *out)
{
    char *argv[] = { (char *)self, (char *)mode, (char *)argument, NULL };
    posix_spawn_file_actions_t actions;
    int ends[2];
    pid_t pid = 0;

    if (pipe(ends) != 0)
        exit(2);
    posix_spawn_file_actions_init(&actions);
    if (ends[1] != 3)
        posix_spawn_file_actions_adddup2(&actions, ends[1], 3);
    if (posix_spawn(&pid, self, &actions, NULL, argv, environ) != 0)
        exit(2);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    fcntl(ends[0], F_SETFL, O_NONBLOCK);
    *out = ends[0];
    return pid;
}

// what the process says within the time, empty for nothing
static const char *said(int fd, int milliseconds)
{
    static char text[256];
    ssize_t n = -1;

    for (int i = 0; i <= milliseconds / 20 && (n = read(fd, text, sizeof(text) - 1)) < 0; i++)
        usleep(20000);
    text[n > 0 ? n : 0] = 0;
    text[strcspn(text, "\n")] = 0;
    return text;
}

static void stop(pid_t pid, int fd)
{
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    close(fd);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    int out, out2, status;
    char number[16];
    double from;
    pid_t pid, other;

    self = argv[0];
    if (argc > 1 && !strcmp(argv[1], "app"))
        return app();
    if (argc > 2 && !strcmp(argv[1], "impostor"))
        return impostor(atoi(argv[2]));
    if (argc > 2 && !strcmp(argv[1], "send"))
        {
        int status = sendTo(atoi(argv[2]), ADDRESS);
        printf("     as another user: %d\n", status);
        return status == noErr ? 0 : 1;
    }
    if (argc > 1 && !strcmp(argv[1], "read")) {
        CFArrayRef items = _LSCopyLaunchItems();
        if (items == NULL || getenv(_LSItemsPipeVariable()) != NULL)
            return 1;
        opened(items);
        return 0;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);

    pid = start("app", NULL, &out);
    check("the app is ready", !strcmp(said(out, 5000), "ready"));
    check("the app gets the address", sendTo(pid, ADDRESS) == noErr && !strcmp(said(out, 2000), ADDRESS));
    check("an address the app does not take is an error", sendTo(pid, "pdno:/secret") == -1708 && !said(out, 300)[0]);
    check("a process without a port is an error", sendTo(getpid(), ADDRESS) == -600);

    snprintf(number, sizeof(number), "%d", pid);
    other = start("impostor", number, &out2);
    check("a process can put another's port under its own pid", !strcmp(said(out2, 5000), "ready"));
    check("but nothing is sent to it", sendTo(other, ADDRESS) == -600 && !said(out, 300)[0]);
    check("and the app still gets its own", sendTo(pid, ADDRESS) == noErr && !strcmp(said(out, 2000), ADDRESS));
    stop(other, out2);

    if (geteuid() == 0) {
        pid_t user = fork();
        if (user == 0) {
            if (setgid(501) != 0 || setuid(501) != 0)
                _exit(3);
            execl(self, self, "send", number, NULL);
            _exit(3);
        }
        waitpid(user, &status, 0);
        check("another user can not send to the app", WIFEXITED(status) && WEXITSTATUS(status) == 1 && !said(out, 300)[0]);
    } else {
        printf("skip another user, needs root\n");
    }

    kill(pid, SIGSTOP);
    from = now();
    status = sendTo(pid, ADDRESS);
    check("an app that hangs gives an error in time", status == -1712 && now() - from < 7);
    kill(pid, SIGCONT);
    check("and does not get the address later", !said(out, 1000)[0]);
    kill(pid, SIGSTOP);
    other = fork();
    if (other == 0) {
        sleep(1);
        kill(pid, SIGKILL);
        _exit(0);
    }
    from = now();
    status = sendTo(pid, ADDRESS);
    check("an app that quits gives an error at once", status == -600 && now() - from < 3);
    waitpid(other, NULL, 0);
    stop(pid, out);

    CFArrayRef urls = list(ADDRESS);
    int end = _LSOpenItemsPipe(urls), fd = fcntl(end, F_DUPFD, 20); /* 3 is taken in the child, and this one is inherited */
    CFRelease(urls);
    close(end);
    snprintf(number, sizeof(number), "%d", fd);
    setenv(_LSItemsPipeVariable(), number, 1);
    pid = start("read", NULL, &out);
    unsetenv(_LSItemsPipeVariable());
    close(fd);
    check("a new app reads the address from the pipe", !strcmp(said(out, 5000), ADDRESS));
    waitpid(pid, &status, 0);
    close(out);

    char *big = malloc(40001);
    memset(big, 'a', 40000);
    memcpy(big, "pdtest:/", 8);
    big[40000] = 0;
    urls = list(big);
    check("one too long for the pipe is an error", _LSOpenItemsPipe(urls) == -1);
    CFRelease(urls);
    free(big);
    printf("%d failures\n", failures);
    return failures != 0;
}
