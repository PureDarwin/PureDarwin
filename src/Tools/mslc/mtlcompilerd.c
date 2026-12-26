// SPDX-License-Identifier: MIT
// mtlcompilerd: compiles Metal source with mslc for the processes that may not run one themselves (a sandboxed GPU
// process asks, this daemon does the exec). It keeps the metallibs it builds and the logs of sources that failed, one
// directory per mslc build, so a source is compiled once per compiler whatever the outcome
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "mtlcompilerd.h"

extern char **environ;

#define ROOT "/var/db/mtlcompilerd"
#define MSLC "/usr/libexec/mslc"
#define MAX_PAYLOAD (16u << 20)

static char cache[256];

// two 64-bit FNV-1a runs over the source, a separator and the macros name the entry
static void key_of(const uint8_t *data, size_t length, char out[33]) {
    uint64_t a = 0xcbf29ce484222325ull, b = 0x84222325cbf29ce4ull;

    for (size_t i = 0; i < length; i++) {
        a = (a ^ data[i]) * 0x100000001b3ull;
        b = (b ^ data[i] ^ (i & 0xff)) * 0x100000001b3ull;
    }
    snprintf(out, 33, "%016llx%016llx", (unsigned long long)a, (unsigned long long)b);
}

static int slurp(const char *path, uint8_t **data, size_t *length) {
    struct stat st;
    int fd = open(path, O_RDONLY);
    size_t done = 0;

    *data = NULL;
    *length = 0;
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) || st.st_size <= 0 || !(*data = malloc((size_t)st.st_size))) {
        close(fd);
        return -1;
    }
    while (done < (size_t)st.st_size) {
        ssize_t n = read(fd, *data + done, (size_t)st.st_size - done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        done += (size_t)n;
    }
    close(fd);
    if (done != (size_t)st.st_size) {
        free(*data);
        *data = NULL;
        return -1;
    }
    *length = done;
    return 0;
}

static int unlink_one(const char *path, const struct stat *st, int type, struct FTW *ftw) {
    (void)st, (void)type, (void)ftw;
    remove(path);
    return 0;
}

// a work directory and whatever mslc left in it
static void remove_tree(const char *path) {
    nftw(path, unlink_one, 8, FTW_DEPTH | FTW_PHYS);
}

static int spit(const char *path, const void *data, size_t length) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    size_t done = 0;

    if (fd < 0)
        return -1;
    while (done < length) {
        ssize_t n = write(fd, (const char *)data + done, length - done);
        if (n <= 0)
            break;
        done += (size_t)n;
    }
    close(fd);
    return done == length ? 0 : -1;
}

// the metallib for the source, from the cache or from mslc. On failure the text says why
static kern_return_t compile(const uint8_t *source, size_t source_length, const uint8_t *macros, size_t macros_length,
                             uint8_t **out, size_t *out_length) {
    char key[33], path[512], failed[512], dir[300], src[330], mac[330], lib[330], errs[330];
    uint8_t *all = malloc(source_length + 1 + macros_length);
    pid_t pid;
    int status = 0, rc, ok = 0;
    const char *argv[] = { "/bin/sh", MSLC, src, "-o", lib, "-include", mac, NULL };
    posix_spawn_file_actions_t fa;

    if (!all)
        return KERN_RESOURCE_SHORTAGE;
    memcpy(all, source, source_length);
    all[source_length] = 0;
    memcpy(all + source_length + 1, macros, macros_length);
    key_of(all, source_length + 1 + macros_length, key);
    free(all);

    snprintf(path, sizeof(path), "%s/%s.metallib", cache, key);
    if (slurp(path, out, out_length) == 0) {
        if (mtlcompilerd_valid_library(*out, *out_length))
            return KERN_SUCCESS;
        free(*out);
        unlink(path);
    }
    // this mslc failed on it before: the same messages, no new compile
    snprintf(failed, sizeof(failed), "%s/%s.failed", cache, key);
    if (slurp(failed, out, out_length) == 0)
        return KERN_FAILURE;

    snprintf(dir, sizeof(dir), "%s/work.XXXXXX", ROOT);
    if (!mkdtemp(dir)) {
        *out = strdup("mtlcompilerd: cannot make a work directory");
        *out_length = strlen((char *)*out);
        return KERN_FAILURE;
    }
    snprintf(src, sizeof(src), "%s/source.metal", dir);
    snprintf(mac, sizeof(mac), "%s/macros.h", dir);
    snprintf(lib, sizeof(lib), "%s/out.metallib", dir);
    snprintf(errs, sizeof(errs), "%s/errors.txt", dir);
    spit(src, source, source_length);
    spit(mac, macros, macros_length);

    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, errs, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    // mslc's temporaries go in the work directory, which goes when the compile is done
    setenv("TMPDIR", dir, 1);
    rc = posix_spawn(&pid, argv[0], &fa, NULL, (char *const *)argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    *out = NULL;
    if (rc == 0) {
        pid_t waited;
        do {
            waited = waitpid(pid, &status, 0);
        } while (waited < 0 && errno == EINTR);
        if (waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            if (slurp(lib, out, out_length) == 0 &&
                mtlcompilerd_valid_library(*out, *out_length)) {
                char part[560];

                snprintf(part, sizeof(part), "%s.%d", path, (int)getpid());
                ok = 1;
                if (spit(part, *out, *out_length) != 0 || rename(part, path) != 0)
                    unlink(part);
            } else {
                free(*out);
                *out = (uint8_t *)strdup("mtlcompilerd: mslc wrote an incomplete or invalid metallib");
                *out_length = *out ? strlen((char *)*out) : 0;
            }
        } else if (slurp(errs, out, out_length) != 0) {
            char text[64];

            snprintf(text, sizeof(text), "mslc exited with status %d", status);
            *out = (uint8_t *)strdup(text);
            *out_length = strlen(text);
        }
    } else {
        *out = (uint8_t *)strdup("mtlcompilerd: cannot run mslc");
        *out_length = strlen((char *)*out);
    }
    if (!ok) {
        // what failed stays in ROOT/failed for whoever fixes mslc: the source, its macros and the messages
        char kept[400], part[560];

        if (*out) {
            snprintf(part, sizeof(part), "%s.%d", failed, (int)getpid());
            if (spit(part, *out, *out_length) == 0 && rename(part, failed) != 0)
                unlink(part);
        }
        mkdir(ROOT "/failed", 0755);
        snprintf(kept, sizeof(kept), ROOT "/failed/%s.metal", key);
        spit(kept, source, source_length);
        snprintf(kept, sizeof(kept), ROOT "/failed/%s.macros.h", key);
        spit(kept, macros, macros_length);
        snprintf(kept, sizeof(kept), ROOT "/failed/%s.log", key);
        spit(kept, *out, *out_length);
    }
    remove_tree(dir);
    return ok ? KERN_SUCCESS : KERN_FAILURE;
}

static void reply(const mach_msg_header_t *req, kern_return_t result, uint8_t *data, size_t length) {
    struct mtlcompilerd_reply rep;

    memset(&rep, 0, sizeof(rep));
    rep.head.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0) | MACH_MSGH_BITS_COMPLEX;
    rep.head.msgh_size = offsetof(struct mtlcompilerd_reply, trailer);
    rep.head.msgh_remote_port = req->msgh_remote_port;
    rep.head.msgh_id = MTLCOMPILERD_COMPILE + 100;
    rep.body.msgh_descriptor_count = 1;
    rep.data.type = MACH_MSG_OOL_DESCRIPTOR;
    rep.data.copy = MACH_MSG_PHYSICAL_COPY;
    if (length > UINT32_MAX || (result == KERN_SUCCESS && (!data || !length))) {
        result = KERN_RESOURCE_SHORTAGE;
        data = NULL;
        length = 0;
    }
    rep.result = result;
    rep.data.address = data;
    rep.data.size = (mach_msg_size_t)length;
    // The kernel copies the bytes during send. The caller still owns the file buffer.
    (void)mach_msg(&rep.head, MACH_SEND_MSG | MACH_SEND_TIMEOUT, rep.head.msgh_size, 0, MACH_PORT_NULL,
                   5000, MACH_PORT_NULL);
}

static void handle(struct mtlcompilerd_request *req) {
    uint8_t *out = NULL;
    size_t out_length = 0;
    const uint8_t *payload = req->payload.address;
    kern_return_t kr;

    if (req->head.msgh_size != offsetof(struct mtlcompilerd_request, trailer) ||
        !(req->head.msgh_bits & MACH_MSGH_BITS_COMPLEX) || req->body.msgh_descriptor_count != 1 ||
        req->payload.type != MACH_MSG_OOL_DESCRIPTOR || !payload ||
        (uint64_t)req->source_length + req->macros_length != req->payload.size || req->payload.size > MAX_PAYLOAD) {
        mach_msg_destroy(&req->head);
        return;
    }
    kr = compile(payload, req->source_length, payload + req->source_length, req->macros_length, &out, &out_length);
    reply(&req->head, kr, out, out_length);
    free(out);
    vm_deallocate(mach_task_self(), (vm_address_t)payload, req->payload.size);
}

int main(void) {
    union {
        mach_msg_header_t head;
        struct mtlcompilerd_request req;
        uint8_t space[1024];
    } msg;
    mach_port_t service;
    uint8_t *version = NULL;
    size_t version_length = 0;
    char name[64] = "unversioned";

    if (bootstrap_check_in(bootstrap_port, MTLCOMPILERD_SERVICE, &service) != KERN_SUCCESS) {
        fprintf(stderr, "mtlcompilerd: no %s service from launchd\n", MTLCOMPILERD_SERVICE);
        return 1;
    }
    // a new mslc never reuses an older one's metallibs
    if (slurp("/usr/share/mslc/version", &version, &version_length) == 0) {
        size_t n = version_length < sizeof(name) - 1 ? version_length : sizeof(name) - 1;

        memcpy(name, version, n);
        name[n] = 0;
        for (char *p = name; *p; p++)
            if (*p == '\n' || *p == '/')
                *p = 0;
    }
    mkdir("/var/db", 0755);
    mkdir(ROOT, 0755);
    snprintf(cache, sizeof(cache), "%s/%s", ROOT, name);
    mkdir(cache, 0755);
    // work directories a killed compile left, and the caches of older mslc builds, which nothing reads again
    DIR *d = opendir(ROOT);
    struct dirent *e;

    while (d && (e = readdir(d))) {
        char old[400];

        if (e->d_name[0] == '.' || !strcmp(e->d_name, "failed") || !strcmp(e->d_name, name))
            continue;
        snprintf(old, sizeof(old), "%s/%s", ROOT, e->d_name);
        remove_tree(old);
    }
    if (d)
        closedir(d);
    for (;;) {
        memset(&msg.head, 0, sizeof(msg.head));
        if (mach_msg(&msg.head, MACH_RCV_MSG, 0, sizeof(msg), service, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL) !=
            MACH_MSG_SUCCESS)
            continue;
        if (msg.head.msgh_id == MTLCOMPILERD_COMPILE)
            handle(&msg.req);
        else
            mach_msg_destroy(&msg.head);
    }
}
