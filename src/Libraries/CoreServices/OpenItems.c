// OpenItems.c - gives files and addresses to the app that is to open them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// An address can be the end of a login and hold its secret, so:
// - a running app gets it in a Mach message. Its port is registered with launchd per process, launchd takes the pid from
//   the kernel, so no other program can register the name for the app or replace it
// - the sender asks first, with no contents, and sends the address only to an app that says it takes it
// - an answer counts only when the kernel says it comes from that process, which may have registered a port of another
// - the app takes messages from its own user and root only
// - a new app gets it through a pipe it inherits, not as an argument others can list
// - nothing here logs an item
#include <CoreServices/OpenItems.h>

enum { kNotHandled = -1708, kNoProcess = -600, kNoAnswer = -1712, kNoMemory = -108 }; /* errAEEventNotHandled and so on */

#ifndef __EMSCRIPTEN__
#include <bsm/libbsm.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// launchd's own interface, the header is not in the SDK
extern kern_return_t bootstrap_register2(mach_port_t bp, char *name, mach_port_t port, uint64_t flags);
extern kern_return_t bootstrap_look_up2(mach_port_t bp, const char *name, mach_port_t *port, pid_t pid, uint64_t flags);
#define PER_PROCESS 1

#define SERVICE "org.puredarwin.open-items"
#define PIPE_VARIABLE "PD_OPEN_ITEMS_FD"
#define PIPE_LIMIT 16384 /* what a pipe holds with nobody reading */
#define ANSWER_TIME 5000 /* milliseconds */

enum { kAsk = 0x4f500001, kGive = 0x4f500002, kAnswer = 0x4f500003 };

typedef struct {
    mach_msg_header_t header;
    mach_msg_body_t body;
    mach_msg_ool_descriptor_t items;
} Request;

typedef struct {
    mach_msg_header_t header;
    int32_t taken;
} Answer;

static _LSTakesItems sTakes;
static _LSOpenItems sOpen;

Boolean _LSItemIsPrivate(CFURLRef url)
{
    static const char *const common[] = { "file", "http", "https", "mailto" };
    CFStringRef scheme = CFURLCopyScheme(url);
    Boolean private = scheme != NULL;

    for (int i = 0; i < 4 && private; i++) {
        CFStringRef s = CFStringCreateWithCString(NULL, common[i], kCFStringEncodingASCII);
        private = CFStringCompare(scheme, s, kCFCompareCaseInsensitive) != kCFCompareEqualTo;
        CFRelease(s);
    }
    if (scheme)
        CFRelease(scheme);
    return private;
}

// paths and addresses as strings. With kindsOnly each is cut to "/" or its scheme, enough to say whether the app takes it
static CFDataRef copyItems(CFArrayRef urls, Boolean kindsOnly)
{
    CFMutableArrayRef items = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    CFDataRef data = NULL;
    CFIndex count = CFArrayGetCount(urls);

    for (CFIndex i = 0; i < count; i++) {
        CFURLRef absolute = CFURLCopyAbsoluteURL(CFArrayGetValueAtIndex(urls, i));
        CFStringRef scheme = CFURLCopyScheme(absolute), item;
        Boolean file = scheme == NULL || CFStringCompare(scheme, CFSTR("file"), kCFCompareCaseInsensitive) == kCFCompareEqualTo;

        if (kindsOnly)
            item = file ? CFRetain(CFSTR("/")) : CFStringCreateWithFormat(NULL, NULL, CFSTR("%@:"), scheme);
        else
            item = file ? CFURLCopyFileSystemPath(absolute, kCFURLPOSIXPathStyle) : CFRetain(CFURLGetString(absolute));
        if (item != NULL) {
            CFArrayAppendValue(items, item);
            CFRelease(item);
        }
        if (scheme)
            CFRelease(scheme);
        CFRelease(absolute);
    }
    if (CFArrayGetCount(items) == count)
        data = CFPropertyListCreateData(NULL, items, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
    CFRelease(items);
    return data;
}

static CFArrayRef createItems(const void *bytes, size_t length)
{
    CFDataRef data = CFDataCreate(NULL, bytes, (CFIndex)length);
    CFTypeRef list = CFPropertyListCreateWithData(NULL, data, kCFPropertyListImmutable, NULL, NULL);

    CFRelease(data);
    if (list == NULL)
        return NULL;
    Boolean good = CFGetTypeID(list) == CFArrayGetTypeID();
    for (CFIndex i = 0; good && i < CFArrayGetCount(list); i++)
        good = CFGetTypeID(CFArrayGetValueAtIndex(list, i)) == CFStringGetTypeID();
    if (good)
        return list;
    CFRelease(list);
    return NULL;
}

// one message and its answer
static OSStatus exchange(mach_port_t port, pid_t pid, mach_msg_id_t what, CFDataRef data)
{
    union {
        Answer answer;
        uint8_t room[sizeof(Answer) + MAX_TRAILER_SIZE];
    } in;
    Request out = {
        .header = { .msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE) | MACH_MSGH_BITS_COMPLEX,
                    .msgh_size = sizeof(out), .msgh_remote_port = port, .msgh_id = what },
        .body = { 1 },
        .items = { .address = (void *)CFDataGetBytePtr(data), .size = (mach_msg_size_t)CFDataGetLength(data),
                   .copy = MACH_MSG_VIRTUAL_COPY, .type = MACH_MSG_OOL_DESCRIPTOR },
    };
    const mach_msg_audit_trailer_t *trailer = (const void *)(in.room + round_msg(sizeof(Answer)));
    mach_port_t reply;
    mach_msg_return_t kr;

    if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &reply) != KERN_SUCCESS)
        return kNoMemory;
    out.header.msgh_local_port = reply;
    kr = mach_msg(&out.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(out), 0, MACH_PORT_NULL, ANSWER_TIME, MACH_PORT_NULL);
    if (kr == MACH_MSG_SUCCESS)
        kr = mach_msg(&in.answer.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT | MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
                          MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT), 0, sizeof(in), reply, ANSWER_TIME, MACH_PORT_NULL);
    else if (kr == MACH_SEND_TIMED_OUT)
        mach_msg_destroy(&out.header);
    mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE, -1);
    if (kr == MACH_SEND_TIMED_OUT || kr == MACH_RCV_TIMED_OUT)
        return kNoAnswer;
    // the kernel answers for an app that quit with the message unread
    if (kr != MACH_MSG_SUCCESS || in.answer.header.msgh_id != kAnswer || in.answer.header.msgh_size != sizeof(Answer))
        return kNoProcess;
    if (trailer->msgh_trailer_size < sizeof(*trailer) || audit_token_to_pid(trailer->msgh_audit) != pid)
        return kNoProcess;
    return in.answer.taken ? noErr : kNotHandled;
}

OSStatus _LSGiveItems(pid_t pid, CFArrayRef urls)
{
    mach_port_t port = MACH_PORT_NULL;
    OSStatus status = kNotHandled;
    Boolean private = false;
    CFDataRef kinds, items;

    if (bootstrap_look_up2(bootstrap_port, SERVICE, &port, pid, PER_PROCESS) != KERN_SUCCESS)
        return kNoProcess;
    for (CFIndex i = 0; i < CFArrayGetCount(urls); i++)
        private = private || _LSItemIsPrivate(CFArrayGetValueAtIndex(urls, i));
    kinds = copyItems(urls, true);
    items = copyItems(urls, false);
    if (kinds != NULL && items != NULL) {
        status = private ? exchange(port, pid, kAsk, kinds) : noErr;
        if (status == noErr) {
            status = exchange(port, pid, kGive, items);
            // a busy app has the message and opens it later
            if (status == kNoAnswer && !private)
                status = noErr;
        }
    }
    if (kinds)
        CFRelease(kinds);
    if (items)
        CFRelease(items);
    mach_port_deallocate(mach_task_self(), port);
    return status;
}

static void answer(mach_msg_header_t *request, Boolean taken)
{
    Answer out = {
        .header = { .msgh_bits = MACH_MSGH_BITS(MACH_MSGH_BITS_REMOTE(request->msgh_bits), 0), .msgh_size = sizeof(out),
                    .msgh_remote_port = request->msgh_remote_port, .msgh_id = kAnswer },
        .taken = taken,
    };

    if (MACH_MSGH_BITS_REMOTE(request->msgh_bits) != MACH_MSG_TYPE_MOVE_SEND_ONCE)
        return;
    if (mach_msg(&out.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(out), 0, MACH_PORT_NULL, 0, MACH_PORT_NULL) == MACH_MSG_SUCCESS)
        request->msgh_remote_port = MACH_PORT_NULL;
}

static void receive(CFMachPortRef port, void *message, CFIndex size, void *info)
{
    Request *r = message;
    const mach_msg_audit_trailer_t *trailer = (const void *)((const uint8_t *)message + round_msg(r->header.msgh_size));
    CFArrayRef items = NULL;
    Boolean taken = false;

    // a run loop asks the kernel for the sender, a message that comes without it is refused
    if (trailer->msgh_trailer_type == MACH_MSG_TRAILER_FORMAT_0 && trailer->msgh_trailer_size >= sizeof(*trailer)) {
        uid_t sender = audit_token_to_euid(trailer->msgh_audit);

        if ((sender == geteuid() || sender == 0) && r->header.msgh_size == sizeof(Request) &&
            (r->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) && r->body.msgh_descriptor_count == 1 &&
            r->items.type == MACH_MSG_OOL_DESCRIPTOR && (r->header.msgh_id == kAsk || r->header.msgh_id == kGive))
            items = createItems(r->items.address, r->items.size);
    }
    if (items != NULL) {
        taken = sTakes(items);
        if (taken && r->header.msgh_id == kGive) {
            // answered first, the app may put up a dialog for what it opens
            answer(&r->header, true);
            sOpen(items);
        } else {
            answer(&r->header, taken);
        }
        CFRelease(items);
    } else {
        answer(&r->header, false);
    }
    mach_msg_destroy(&r->header);
}

void _LSListenForItems(_LSTakesItems takes, _LSOpenItems open, CFStringRef otherMode)
{
    CFMachPortRef port;
    CFRunLoopSourceRef source;

    if (sTakes != NULL || (port = CFMachPortCreate(NULL, receive, NULL, NULL)) == NULL)
        return;
    mach_port_t name = CFMachPortGetPort(port);
    if (bootstrap_register2(bootstrap_port, (char *)SERVICE, name, PER_PROCESS) != KERN_SUCCESS) {
        CFMachPortInvalidate(port);
        CFRelease(port);
        return;
    }
    sTakes = takes;
    sOpen = open;
    source = CFMachPortCreateRunLoopSource(NULL, port, 0);
    CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
    if (otherMode)
        CFRunLoopAddSource(CFRunLoopGetMain(), source, otherMode);
    CFRelease(source);
}

// the end a new app reads, already filled. -1 when the items do not fit or can not be written
int _LSOpenItemsPipe(CFArrayRef urls)
{
    CFDataRef data = copyItems(urls, false);
    int ends[2], result = -1, high;

    if (data != NULL && CFDataGetLength(data) <= PIPE_LIMIT && pipe(ends) == 0) {
        fcntl(ends[0], F_SETFD, FD_CLOEXEC);
        fcntl(ends[1], F_SETFD, FD_CLOEXEC);
        fcntl(ends[1], F_SETFL, O_NONBLOCK);
        if (write(ends[1], CFDataGetBytePtr(data), (size_t)CFDataGetLength(data)) == CFDataGetLength(data))
            result = ends[0];
        // never one of the standard three
        if (result >= 0 && result < 3 && (high = fcntl(result, F_DUPFD_CLOEXEC, 3)) != result) {
            close(result);
            result = high;
        } else if (result < 0) {
            close(ends[0]);
        }
        close(ends[1]);
    }
    if (data)
        CFRelease(data);
    return result;
}

const char *_LSItemsPipeVariable(void)
{
    return PIPE_VARIABLE;
}

CFArrayRef _LSCopyLaunchItems(void)
{
    const char *value = getenv(PIPE_VARIABLE);
    char bytes[PIPE_LIMIT];
    size_t length = 0;
    struct stat st;
    ssize_t n;
    int fd;

    if (value == NULL)
        return NULL;
    fd = atoi(value);
    unsetenv(PIPE_VARIABLE);
    // the variable can be left over from a parent, then this is no pipe or an empty one
    if (fd < 3 || fstat(fd, &st) != 0 || !S_ISFIFO(st.st_mode))
        return NULL;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    while (length < sizeof(bytes) && ((n = read(fd, bytes + length, sizeof(bytes) - length)) > 0 || (n < 0 && errno == EINTR)))
        length += n > 0 ? (size_t)n : 0;
    close(fd);
    CFArrayRef items = length ? createItems(bytes, length) : NULL;
    memset_s(bytes, sizeof(bytes), 0, sizeof(bytes));
    return items;
}
#else
// one program in a page, there is no other app to give anything to
Boolean _LSItemIsPrivate(CFURLRef url) { return false; }
OSStatus _LSGiveItems(pid_t pid, CFArrayRef urls) { return kNoProcess; }
void _LSListenForItems(_LSTakesItems takes, _LSOpenItems open, CFStringRef otherMode) { }
int _LSOpenItemsPipe(CFArrayRef urls) { return -1; }
const char *_LSItemsPipeVariable(void) { return ""; }
CFArrayRef _LSCopyLaunchItems(void) { return NULL; }
#endif
