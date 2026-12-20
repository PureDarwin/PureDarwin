// xip.c - expand .xip archives (signed xar holding a pbzx-compressed cpio) into the current directory
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Written from public format descriptions and black-box observation, without Apple's xip:
// - xar: the header, table of contents and heap layout as documented on the xar project wiki
//   (https://github.com/mackyle/xar/wiki/xarformat) and the xar(1) manual page.
// - pbzx: "pbzx" magic, a big-endian 64-bit chunk size, then chunks of a 64-bit uncompressed size and a 64-bit
//   stored size, each chunk an XZ stream unless both sizes are equal, when it is stored as is. Described by
//   Jonathan Levin, http://newosxbook.com/articles/OTA.html, and others.
// - cpio "odc" (portable ASCII, magic 070707): POSIX.1-1988 / SUSv2 pax, "cpio Interchange Format".
// - liblzma (XZ Utils) decodes the chunks, it is 0BSD / public domain.
//
// It streams: the archive is read once, one pbzx chunk is held at a time (16 MiB in and out at most for
// Apple's archives), so memory does not grow with the archive.

#include "pdai.h"
#include "sha.h"
#include "xipsig.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <limits.h>
#include <lzma.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static const char *prog = "xip";
static int quiet, progress;

static void warnx_(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    fprintf(stderr, "%s: ", prog);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static uint64_t be(const uint8_t *p, int n)
{
    uint64_t v = 0;

    while (n--)
        v = v << 8 | *p++;
    return v;
}

static int preadAll(int fd, void *buf, size_t n, uint64_t off)
{
    uint8_t *p = buf;

    while (n > 0) {
        ssize_t r = pread(fd, p, n, (off_t)off);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        p += r, n -= r, off += r;
    }
    return 0;
}

static int writeAll(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;

    while (n > 0) {
        ssize_t r = write(fd, p, n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        p += r, n -= r;
    }
    return 0;
}

// ---- table of contents, read with plain string scanning: it is small and machine written

// the text of the first <tag>...</tag> after p and before end, into out
static int tagText(const char *p, const char *end, const char *tag, char *out, size_t len)
{
    char open[64];
    size_t ol = (size_t)snprintf(open, sizeof(open), "<%s", tag);

    for (const char *q = strstr(p, open); q != NULL && q < end; q = strstr(q + 1, open)) {
        if (q[ol] != '>' && q[ol] != ' ')
            continue;
        const char *v = strchr(q, '>'), *ve = v ? strchr(v + 1, '<') : NULL;
        if (v == NULL || ve == NULL || ve > end)
            return -1;
        snprintf(out, len, "%.*s", (int)(ve - v - 1), v + 1);
        return 0;
    }
    return -1;
}

static int hexBytes(const char *s, uint8_t *out, size_t max)
{
    size_t n = 0;

    while (s[0] && s[1] && n < max) {
        unsigned v;
        if (sscanf(s, "%2x", &v) != 1)
            return -1;
        out[n++] = (uint8_t)v;
        s += 2;
    }
    return (int)n;
}

static size_t b64decode(const char *s, const char *end, uint8_t *out)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;

    for (; s < end && *s != '='; s++) {
        const char *a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const char *c = strchr(a, *s);
        if (c == NULL || *s == 0)
            continue;
        acc = acc << 6 | (uint32_t)(c - a);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return n;
}

struct xar {
    int fd;
    uint64_t size, heap;
    char *toc;
    uint8_t tocDigest[32];
    int tocBits;
    // the Content file's place in the heap and its stored checksum
    uint64_t contentOff, contentLen;
    int contentBits;
    uint8_t contentSum[32];
    char encoding[128];
};

enum { SIG_NONE, SIG_VERIFIED, SIG_BAD };

// opens the archive and checks the table of contents checksum, -1 when it is not a sound xar
static int xarOpen(struct xar *x, const char *path, int needContent)
{
    uint8_t h[28];
    struct stat st;

    memset(x, 0, sizeof(*x));
    if ((x->fd = open(path, O_RDONLY)) < 0) {
        warnx_("%s: %s", path, strerror(errno));
        return -1;
    }
    if (fstat(x->fd, &st) != 0 || preadAll(x->fd, h, sizeof(h), 0) != 0 || memcmp(h, "xar!", 4) != 0) {
        warnx_("%s: not a xip archive", path);
        return -1;
    }
    x->size = st.st_size;
    uint64_t hsize = be(h + 4, 2), tocC = be(h + 8, 8), tocU = be(h + 16, 8);
    uint32_t alg = (uint32_t)be(h + 24, 4);
    if (hsize < 28 || tocC > (64u << 20) || tocU > (256u << 20) || hsize + tocC > x->size) {
        warnx_("%s: damaged xar header", path);
        return -1;
    }
    uint8_t *z = malloc(tocC);
    x->toc = malloc(tocU + 1);
    uLongf ul = tocU;
    if (preadAll(x->fd, z, tocC, hsize) != 0 || uncompress((Bytef *)x->toc, &ul, z, tocC) != Z_OK || ul != tocU) {
        warnx_("%s: cannot read the table of contents", path);
        return -1;
    }
    x->toc[tocU] = 0;
    x->heap = hsize + tocC;

    // the checksum of the compressed table of contents, stored in the heap where <checksum> says
    char style[32] = "", buf[64];
    const char *ck = strstr(x->toc, "<checksum"), *fileStart = strstr(x->toc, "<file");
    x->tocBits = alg == 1 ? 1 : alg == 2 ? 0 : 0;
    if (ck && (!fileStart || ck < fileStart)) {
        const char *st1 = strstr(ck, "style=\"");
        if (st1)
            sscanf(st1 + 7, "%31[^\"]", style);
        x->tocBits = strcmp(style, "sha1") == 0 ? 1 : strcmp(style, "sha256") == 0 ? 256 : 0;
    }
    if (x->tocBits == 0 || ck == NULL) {
        warnx_("%s: the table of contents has no checksum this tool knows (%s)", path, style);
        return -1;
    }
    const char *ckEnd = strstr(ck, "</checksum>");
    uint64_t off = 0, sz = 0;
    if (tagText(ck, ckEnd, "offset", buf, sizeof(buf)) == 0)
        off = strtoull(buf, NULL, 10);
    if (tagText(ck, ckEnd, "size", buf, sizeof(buf)) == 0)
        sz = strtoull(buf, NULL, 10);
    uint8_t stored[32];
    struct sha s;
    shaInit(&s, x->tocBits);
    shaUpdate(&s, z, tocC);
    size_t dl = shaFinal(&s, x->tocDigest);
    free(z);
    if (sz != dl || preadAll(x->fd, stored, dl, x->heap + off) != 0 || memcmp(stored, x->tocDigest, dl) != 0) {
        warnx_("%s: the table of contents checksum does not match, the archive is damaged", path);
        return -1;
    }

    // the Content file
    const char *f = strstr(x->toc, "<name>Content</name>");
    const char *fs = NULL;
    for (const char *q = x->toc; f && (q = strstr(q, "<file")) != NULL && q < f; q++)
        fs = q;
    if (f == NULL || fs == NULL) {
        if (!needContent)
            return 0;
        warnx_("%s: no Content in the archive", path);
        return -1;
    }
    const char *data = strstr(fs, "<data>"), *dataEnd = data ? strstr(data, "</data>") : NULL;
    if (data == NULL || dataEnd == NULL || tagText(data, dataEnd, "offset", buf, sizeof(buf)) != 0) {
        warnx_("%s: Content has no data", path);
        return -1;
    }
    x->contentOff = strtoull(buf, NULL, 10);
    if (tagText(data, dataEnd, "length", buf, sizeof(buf)) == 0)
        x->contentLen = strtoull(buf, NULL, 10);
    const char *enc = strstr(data, "<encoding style=\"");
    if (enc && enc < dataEnd)
        sscanf(enc + 17, "%127[^\"]", x->encoding);
    const char *ac = strstr(data, "<archived-checksum style=\"");
    if (ac && ac < dataEnd) {
        sscanf(ac + 26, "%31[^\"]", style);
        if (tagText(ac, dataEnd, "archived-checksum", buf, sizeof(buf)) == 0) {
            int bits = strcmp(style, "sha1") == 0 ? 1 : strcmp(style, "sha256") == 0 ? 256 : 0;
            if (bits && hexBytes(buf, x->contentSum, sizeof(x->contentSum)) == (bits == 1 ? 20 : 32))
                x->contentBits = bits;
        }
    }
    if (x->heap + x->contentOff + x->contentLen > x->size) {
        warnx_("%s: the archive is truncated", path);
        return -1;
    }
    return 0;
}

// the signature: SIG_NONE when there is none, else checked against the certificates it carries
static int xarSignature(struct xar *x, char *signer, size_t signerLen, char *why, size_t whyLen)
{
    const char *sg = strstr(x->toc, "<signature");
    const char *fileStart = strstr(x->toc, "<file");
    char buf[64];

    snprintf(signer, signerLen, "(none)");
    if (sg == NULL || (fileStart && sg > fileStart)) {
        snprintf(why, whyLen, "the archive is not signed");
        return SIG_NONE;
    }
    const char *end = strstr(sg, "</signature>");
    if (end == NULL || strstr(sg, "style=\"RSA\"") == NULL || strstr(sg, "style=\"RSA\"") > end) {
        snprintf(why, whyLen, "unsupported signature kind");
        return SIG_BAD;
    }
    uint64_t off = 0, sz = 0;
    if (tagText(sg, end, "offset", buf, sizeof(buf)) == 0)
        off = strtoull(buf, NULL, 10);
    if (tagText(sg, end, "size", buf, sizeof(buf)) == 0)
        sz = strtoull(buf, NULL, 10);
    if (x->tocBits != 1) {
        snprintf(why, whyLen, "RSA signatures over %s checksums are not supported", "SHA-256");
        return SIG_BAD;
    }
    uint8_t sig[512], *certs[8];
    size_t lens[8];
    int n = 0;
    if (sz == 0 || sz > sizeof(sig) || preadAll(x->fd, sig, sz, x->heap + off) != 0) {
        snprintf(why, whyLen, "the signature cannot be read");
        return SIG_BAD;
    }
    for (const char *c = strstr(sg, "<X509Certificate>"); c && c < end && n < 8; c = strstr(c + 1, "<X509Certificate>")) {
        const char *b = c + 17, *e = strstr(b, "</X509Certificate>");
        if (e == NULL || e > end)
            break;
        certs[n] = malloc((size_t)(e - b));
        lens[n] = b64decode(b, e, certs[n]);
        n++;
    }
    int r = xipVerifyChain((const uint8_t *const *)certs, lens, n, x->tocDigest, sig, sz, signer, signerLen, why, whyLen);
    for (int i = 0; i < n; i++)
        free(certs[i]);
    return r == 0 ? SIG_VERIFIED : SIG_BAD;
}

// ---- the Content stream: heap bytes, hashed as they go, then pbzx chunks

struct stream {
    int fd;
    uint64_t pos, end, total;
    struct sha sum;
    int sumBits;
    // pbzx
    uint8_t *in, *out;
    size_t inCap, outCap, outLen, outPos;
    int raw;          // Content is a bare cpio, no pbzx
    int eof;
    time_t lastShown;
    int lastPct;
};

static int heapRead(struct stream *s, void *buf, size_t n)
{
    if (s->end - s->pos < n || preadAll(s->fd, buf, n, s->pos) != 0)
        return -1;
    s->pos += n;
    if (s->sumBits)
        shaUpdate(&s->sum, buf, n);
    return 0;
}

static void showProgress(struct stream *s, int done)
{
    int pct = s->total ? (int)((s->pos - (s->end - s->total)) * 100 / s->total) : 100;
    time_t now = time(NULL);

    if (!progress || (!done && pct == s->lastPct && now == s->lastShown))
        return;
    s->lastPct = pct, s->lastShown = now;
    if (progress == 2)
        fprintf(stderr, "PROGRESS %d\n", pct);
    else
        fprintf(stderr, "\r%s: expanding %3d%%%s", prog, pct, done ? "\n" : "");
}

// the next run of payload bytes, at most max of them, NULL at the end
static const uint8_t *payload(struct stream *s, size_t max, size_t *got)
{
    while (s->outPos == s->outLen) {
        uint8_t h[16];
        if (s->pos == s->end || s->eof)
            return NULL;
        if (s->raw) {
            size_t n = s->end - s->pos < s->outCap ? (size_t)(s->end - s->pos) : s->outCap;
            if (heapRead(s, s->out, n) != 0)
                return NULL;
            s->outLen = n, s->outPos = 0;
            break;
        }
        if (heapRead(s, h, 16) != 0)
            return NULL;
        uint64_t usize = be(h, 8), csize = be(h + 8, 8);
        if (usize > (1u << 30) || csize > (1u << 30)) {
            warnx_("damaged pbzx chunk");
            return NULL;
        }
        if (usize > s->outCap) {
            s->out = realloc(s->out, usize);
            s->outCap = usize;
        }
        if (csize > s->inCap) {
            s->in = realloc(s->in, csize);
            s->inCap = csize;
        }
        if (heapRead(s, s->in, csize) != 0)
            return NULL;
        if (csize == usize) {
            memcpy(s->out, s->in, usize);
            s->outLen = usize;
        } else {
            uint64_t memlimit = UINT64_MAX;
            size_t inPos = 0, outPos = 0;
            lzma_ret r = lzma_stream_buffer_decode(&memlimit, 0, NULL, s->in, &inPos, csize, s->out, &outPos, usize);
            if (r != LZMA_OK || outPos != usize) {
                warnx_("an XZ chunk does not decode (%d)", (int)r);
                return NULL;
            }
            s->outLen = outPos;
        }
        s->outPos = 0;
        showProgress(s, 0);
    }
    size_t n = s->outLen - s->outPos < max ? s->outLen - s->outPos : max;
    *got = n;
    s->outPos += n;
    return s->out + s->outPos - n;
}

static int payloadRead(struct stream *s, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t got;

    while (n > 0) {
        const uint8_t *q = payload(s, n, &got);
        if (q == NULL)
            return -1;
        memcpy(p, q, got);
        p += got, n -= got;
    }
    return 0;
}

// ---- cpio

static uint64_t octal(const char *p, int n)
{
    uint64_t v = 0;

    while (n--) {
        if (*p < '0' || *p > '7')
            return UINT64_MAX;
        v = v << 3 | (uint64_t)(*p++ - '0');
    }
    return v;
}

struct pending {
    struct pending *next;
    char *path;
};

// one inode: the path holding its real bytes once seen, and the entries that only carried the placeholder
struct link {
    uint64_t key, size;
    uint8_t sum[20];
    char *path;
    int used, real;
    struct pending *waiting;
};

struct dir {
    char *path;
    mode_t mode;
    time_t mtime;
};

struct expand {
    struct link *links;
    size_t nlinks, capLinks;
    struct dir *dirs;
    size_t ndirs, capDirs;
    uint64_t files, bytes, symlinks, hardlinks, dirsMade, errors, placeholders;
    int root;
};

static struct link *findLink(struct expand *e, uint64_t key)
{
    if (e->capLinks == 0)
        return NULL;
    for (size_t i = key % e->capLinks;; i = (i + 1) % e->capLinks) {
        if (!e->links[i].used)
            return NULL;
        if (e->links[i].key == key)
            return &e->links[i];
    }
}

static struct link *addLink(struct expand *e, uint64_t key, const char *path)
{
    if ((e->nlinks + 1) * 2 > e->capLinks) {
        struct link *old = e->links;
        size_t oldCap = e->capLinks;
        e->capLinks = oldCap ? oldCap * 2 : 1024;
        e->links = calloc(e->capLinks, sizeof(*e->links));
        e->nlinks = 0;
        for (size_t i = 0; i < oldCap; i++)
            if (old[i].used)
                *addLink(e, old[i].key, NULL) = old[i];
        free(old);
    }
    size_t i = key % e->capLinks;
    while (e->links[i].used)
        i = (i + 1) % e->capLinks;
    e->links[i].used = 1;
    e->links[i].key = key;
    e->links[i].path = path ? strdup(path) : NULL;
    e->links[i].real = 0;
    e->links[i].waiting = NULL;
    e->nlinks++;
    return &e->links[i];
}

static void mkparents(const char *path)
{
    char p[PATH_MAX];

    snprintf(p, sizeof(p), "%s", path);
    for (char *s = strchr(p + 1, '/'); s != NULL; s = strchr(s + 1, '/')) {
        *s = 0;
        mkdir(p, 0755);
        *s = '/';
    }
}

static void setTimes(const char *path, time_t mtime, int follow)
{
    struct timeval tv[2] = { { mtime, 0 }, { mtime, 0 } };

    if (follow)
        utimes(path, tv);
    else
        lutimes(path, tv);
}

// path becomes another name for target
static int linkOver(const char *target, const char *path)
{
    char tmp[PATH_MAX];

    snprintf(tmp, sizeof(tmp), "%s.xip-link", path);
    if (link(target, tmp) == 0 && rename(tmp, path) == 0)
        return 0;
    unlink(tmp);
    return -1;
}

// writes size bytes of payload into fd (or skips them when fd < 0), hashing them into sum when given and
// keeping the first bytes in head
static int copyOut(struct stream *s, int fd, uint64_t size, struct sha *sum, uint8_t *head, size_t *headLen)
{
    int bad = 0;

    while (size > 0) {
        size_t got;
        const uint8_t *p = payload(s, size > (1u << 24) ? (1u << 24) : (size_t)size, &got);
        if (p == NULL)
            return -1;
        if (fd >= 0 && !bad && writeAll(fd, p, got) != 0)
            bad = 1;
        if (sum)
            shaUpdate(sum, p, got);
        if (head && *headLen < 10) {
            size_t k = got < 10 - *headLen ? got : 10 - *headLen;
            memcpy(head + *headLen, p, k);
            *headLen += k;
        }
        size -= got;
    }
    return bad ? -2 : 0;
}

static int expandCpio(struct stream *s, struct expand *e)
{
    char h[76], name[PATH_MAX + 1];

    for (;;) {
        if (payloadRead(s, h, 6) != 0) {
            warnx_("the payload ends without a cpio trailer");
            return -1;
        }
        if (memcmp(h, "070707", 6) != 0) {
            warnx_("the payload is not an odc cpio archive (%.6s)", h);
            return -1;
        }
        if (payloadRead(s, h + 6, 70) != 0)
            return -1;
        uint64_t dev = octal(h + 6, 6), ino = octal(h + 12, 6), mode = octal(h + 18, 6), uid = octal(h + 24, 6);
        uint64_t gid = octal(h + 30, 6), nlink = octal(h + 36, 6), mtime = octal(h + 48, 11);
        uint64_t nsize = octal(h + 59, 6), fsize = octal(h + 65, 11);
        if (nsize == 0 || nsize > PATH_MAX || fsize == UINT64_MAX || mode == UINT64_MAX) {
            warnx_("damaged cpio header");
            return -1;
        }
        if (payloadRead(s, name, nsize) != 0)
            return -1;
        name[nsize - 1] = 0;
        if (strcmp(name, "TRAILER!!!") == 0)
            return 0;

        const char *rel = name;
        while (rel[0] == '.' && rel[1] == '/')
            rel += 2;
        while (rel[0] == '/')
            rel++;
        if (rel[0] == 0 || strcmp(rel, ".") == 0 || strcmp(rel, "..") == 0 || strncmp(rel, "../", 3) == 0 ||
            strstr(rel, "/../") != NULL || (strlen(rel) >= 3 && strcmp(rel + strlen(rel) - 3, "/..") == 0)) {
            if (rel[0] != 0 && strcmp(rel, ".") != 0)
                warnx_("skipping unsafe path %s", name);
            if (copyOut(s, -1, fsize, NULL, NULL, NULL) == -1)
                return -1;
            continue;
        }

        mode_t perm = mode & 07777;
        if (S_ISDIR(mode)) {
            if (mkdir(rel, 0700) != 0 && errno != EEXIST) {
                mkparents(rel);
                if (mkdir(rel, 0700) != 0 && errno != EEXIST) {
                    warnx_("%s: %s", rel, strerror(errno));
                    e->errors++;
                }
            }
            chmod(rel, perm | 0700);
            if (e->ndirs == e->capDirs) {
                e->capDirs = e->capDirs ? e->capDirs * 2 : 4096;
                e->dirs = realloc(e->dirs, e->capDirs * sizeof(*e->dirs));
            }
            e->dirs[e->ndirs++] = (struct dir){ strdup(rel), perm, (time_t)mtime };
            if (e->root)
                lchown(rel, uid, gid);
            e->dirsMade++;
            if (copyOut(s, -1, fsize, NULL, NULL, NULL) == -1)
                return -1;
            continue;
        }
        if (S_ISLNK(mode)) {
            char target[PATH_MAX + 1];
            if (fsize > PATH_MAX || payloadRead(s, target, fsize) != 0)
                return -1;
            target[fsize] = 0;
            unlink(rel);
            if (symlink(target, rel) != 0) {
                mkparents(rel);
                if (symlink(target, rel) != 0) {
                    warnx_("%s: %s", rel, strerror(errno));
                    e->errors++;
                    continue;
                }
            }
            if (e->root)
                lchown(rel, uid, gid);
            setTimes(rel, mtime, 0);
            e->symlinks++;
            continue;
        }
        if (!S_ISREG(mode)) {
            // devices and fifos do not appear in application archives, made only when root
            if (e->root && mknod(rel, (mode_t)mode, (dev_t)octal(h + 42, 6)) != 0)
                e->errors++;
            if (copyOut(s, -1, fsize, NULL, NULL, NULL) == -1)
                return -1;
            continue;
        }

        // hard links: entries sharing a device, inode and size. Apple's archives give every entry of a link the
        // full size but the bytes only once, the other entries hold "NULLcanary" and spaces (seen in Xcode's .xip).
        // The odc inode field is too narrow for big archives, so unrelated files can share an inode: a file with
        // real bytes becomes a link only when they match the bytes already seen for that inode.
        uint64_t key = ((dev << 32 ^ ino) * 1000003) ^ fsize;
        struct link *first = nlink > 1 ? findLink(e, key) : NULL;
        struct sha sum;
        uint8_t head[10] = { 0 };
        size_t headLen = 0;
        if (nlink > 1)
            shaInit(&sum, 1);
        unlink(rel);
        int fd = open(rel, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0 && errno == ENOENT) {
            mkparents(rel);
            fd = open(rel, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        }
        if (fd < 0) {
            warnx_("%s: %s", rel, strerror(errno));
            e->errors++;
        }
        int r = copyOut(s, fd, fsize, nlink > 1 ? &sum : NULL, head, &headLen);
        if (r == -1) {
            if (fd >= 0)
                close(fd);
            return -1;
        }
        if (fd >= 0) {
            if (r != 0) {
                warnx_("%s: %s", rel, strerror(errno));
                e->errors++;
            }
            if (e->root)
                fchown(fd, uid, gid);
            fchmod(fd, perm);
            close(fd);
            setTimes(rel, mtime, 1);
        }
        if (nlink > 1 && fd >= 0) {
            uint8_t d[20];
            int placeholder = headLen == 10 && memcmp(head, "NULLcanary", 10) == 0;
            shaFinal(&sum, d);
            if (first == NULL) {
                first = addLink(e, key, placeholder ? NULL : rel);
                first->size = fsize;
                if (placeholder) {
                    first->path = NULL;
                } else {
                    first->real = 1;
                    memcpy(first->sum, d, 20);
                }
            }
            if (placeholder && first->real) {
                if (linkOver(first->path, rel) == 0)
                    e->hardlinks++;
            } else if (placeholder) {
                struct pending *w = malloc(sizeof(*w));
                e->placeholders++;
                w->path = strdup(rel);
                w->next = first->waiting;
                first->waiting = w;
            } else if (!first->real) {
                first->real = 1;
                first->path = strdup(rel);
                memcpy(first->sum, d, 20);
            } else if (strcmp(first->path, rel) != 0 && memcmp(first->sum, d, 20) == 0) {
                if (linkOver(first->path, rel) == 0)
                    e->hardlinks++;
            }
            // the placeholders waiting for these bytes
            while (first->real && first->waiting) {
                struct pending *w = first->waiting;
                first->waiting = w->next;
                if (linkOver(first->path, w->path) == 0)
                    e->hardlinks++;
                e->placeholders--;
                free(w->path);
                free(w);
            }
        }
        e->files++;
        e->bytes += fsize;
    }
}

static int expand(const char *path, int verify)
{
    struct xar x;
    char signer[256], why[256];

    if (xarOpen(&x, path, 1) != 0)
        return 1;
    int sig = xarSignature(&x, signer, sizeof(signer), why, sizeof(why));
    if (!quiet) {
        fprintf(stderr, "%s: table of contents checksum: ok\n", prog);
        if (sig == SIG_VERIFIED)
            fprintf(stderr, "%s: signature: verified, signed by %s (%s)\n", prog, signer, why);
        else
            fprintf(stderr, "%s: signature: %s, %s\n", prog, sig == SIG_NONE ? "none" : "NOT VALID", why);
    }
    if (sig == SIG_BAD && verify) {
        warnx_("%s: the signature is not valid (%s), not expanding", path, why);
        return 1;
    }

    struct stream s;
    memset(&s, 0, sizeof(s));
    s.fd = x.fd;
    s.pos = x.heap + x.contentOff;
    s.end = s.pos + x.contentLen;
    s.total = x.contentLen;
    s.lastPct = -1;
    if (x.contentBits) {
        s.sumBits = x.contentBits;
        shaInit(&s.sum, x.contentBits);
    }
    if (x.encoding[0] && strcmp(x.encoding, "application/octet-stream") != 0) {
        warnx_("%s: Content is encoded as %s, which xip archives do not use", path, x.encoding);
        return 1;
    }
    uint8_t ph[12];
    if (heapRead(&s, ph, 4) != 0)
        return 1;
    if (memcmp(ph, "pbzx", 4) == 0) {
        if (heapRead(&s, ph + 4, 8) != 0)
            return 1;
    } else if (memcmp(ph, "0707", 4) == 0) {
        // a bare cpio: hand the 4 bytes back through the output buffer
        s.raw = 1;
        s.out = malloc(1 << 20);
        s.outCap = 1 << 20;
        memcpy(s.out, ph, 4);
        s.outLen = 4;
    } else {
        warnx_("%s: Content is neither pbzx nor cpio", path);
        return 1;
    }

    struct expand e;
    memset(&e, 0, sizeof(e));
    e.root = geteuid() == 0;
    umask(0);
    int r = expandCpio(&s, &e);
    // whatever is left of the Content is read for the checksum
    while (r == 0 && s.pos < s.end) {
        uint8_t buf[65536];
        size_t n = s.end - s.pos < sizeof(buf) ? (size_t)(s.end - s.pos) : sizeof(buf);
        if (heapRead(&s, buf, n) != 0)
            r = -1;
    }
    showProgress(&s, 1);
    for (size_t i = e.ndirs; i-- > 0;) {
        chmod(e.dirs[i].path, e.dirs[i].mode);
        setTimes(e.dirs[i].path, e.dirs[i].mtime, 0);
    }
    if (r != 0) {
        warnx_("%s: expanding failed", path);
        return 1;
    }
    if (s.sumBits) {
        uint8_t d[32];
        size_t n = shaFinal(&s.sum, d);
        if (memcmp(d, x.contentSum, n) != 0) {
            warnx_("%s: the Content checksum does not match, the archive is damaged", path);
            return 1;
        }
    }
    if (!quiet)
        fprintf(stderr, "%s: %llu files (%llu bytes), %llu directories, %llu symlinks, %llu hard links, content checksum %s%s\n",
                prog, (unsigned long long)e.files, (unsigned long long)e.bytes, (unsigned long long)e.dirsMade,
                (unsigned long long)e.symlinks, (unsigned long long)e.hardlinks, s.sumBits ? "ok" : "absent",
                e.errors ? ", with errors" : "");
    if (e.placeholders)
        warnx_("%llu hard links never got their bytes and hold a placeholder", (unsigned long long)e.placeholders);
    return e.errors ? 1 : 0;
}

// Expanding into /Applications as a user who cannot write it: the archive is expanded into a private folder,
// then each app in it goes in through the install helper, which asks an administrator first
static int installStaged(const char *staging)
{
    DIR *d = opendir(staging);
    struct dirent *de;
    pdai_session *session = NULL;
    int status = 0;

    while (d != NULL && (de = readdir(d)) != NULL) {
        char from[PATH_MAX], to[PATH_MAX];
        size_t n = strlen(de->d_name);
        struct stat st;
        int err;

        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        snprintf(from, sizeof(from), "%s/%s", staging, de->d_name);
        snprintf(to, sizeof(to), "%s/%s", PDAI_ROOT, de->d_name);
        if (n < 5 || strcmp(de->d_name + n - 4, ".app") != 0 || lstat(from, &st) != 0 || !S_ISDIR(st.st_mode)) {
            warnx_("%s is not an app, only apps can be installed in %s", de->d_name, PDAI_ROOT);
            status = 1;
            continue;
        }
        if (lstat(to, &st) == 0) {
            warnx_("%s already exists in %s", de->d_name, PDAI_ROOT);
            status = 1;
            continue;
        }
        if (session == NULL && (err = pdai_open(&session)) != 0) {
            warnx_("not authorized to install in %s: %s", PDAI_ROOT, strerror(err));
            status = 1;
            break;
        }
        if ((err = pdai_copy(session, from, to)) != 0) {
            warnx_("could not install %s: %s", de->d_name, strerror(err));
            status = 1;
        } else if (!quiet) {
            fprintf(stderr, "%s: installed %s\n", prog, to);
        }
    }
    if (d)
        closedir(d);
    if (session)
        pdai_close(session);
    return status;
}

static void removeTree(const char *path)
{
    char *paths[] = { (char *)path, NULL };
    FTS *fts = fts_open(paths, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, NULL);
    FTSENT *e;

    while (fts != NULL && (e = fts_read(fts)) != NULL) {
        if (e->fts_info == FTS_D)
            chmod(e->fts_path, 0700);
        else if (e->fts_info == FTS_DP)
            rmdir(e->fts_path);
        else if (e->fts_info != FTS_DNR)
            unlink(e->fts_path);
    }
    if (fts)
        fts_close(fts);
}

// --check: what pkgutil --check-signature reports, without expanding
static int check(const char *path)
{
    struct xar x;
    char signer[256], why[256];

    if (xarOpen(&x, path, 0) != 0)
        return 1;
    int sig = xarSignature(&x, signer, sizeof(signer), why, sizeof(why));
    printf("Archive: %s\n", path);
    printf("   Table of contents checksum: ok\n");
    if (sig == SIG_VERIFIED)
        printf("   Status: signed, signature verified by PureDarwin xip\n   Signer: %s\n   Chain: %s\n", signer, why);
    else if (sig == SIG_NONE)
        printf("   Status: no signature\n");
    else
        printf("   Status: signature NOT valid: %s\n", why);
    printf("   Not checked: certificate dates, revocation, Apple's notarisation rules\n");
    return sig == SIG_VERIFIED ? 0 : 1;
}

static void usage(void)
{
    fprintf(stderr, "usage: %s --expand [--keep-signature] archive.xip ...\n"
                    "       %s --check archive.xip\n"
                    "Expands into the current directory (in /Applications, through the install helper). --progress or --progress=lines shows progress, -q is quiet,\n"
                    "--no-verify expands even when the signature is not valid.\n",
            prog, prog);
}

int main(int argc, char **argv)
{
    int doExpand = 0, doCheck = 0, verify = 1, status = 0, n = 0;

    progress = isatty(2);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--expand") == 0)
            doExpand = 1;
        else if (strcmp(argv[i], "--check") == 0)
            doCheck = 1;
        else if (strcmp(argv[i], "--keep-signature") == 0)
            ;
        else if (strcmp(argv[i], "--no-verify") == 0)
            verify = 0;
        else if (strcmp(argv[i], "--progress") == 0)
            progress = 1;
        else if (strcmp(argv[i], "--progress=lines") == 0)
            progress = 2;
        else if (strcmp(argv[i], "-q") == 0)
            quiet = 1, progress = 0;
        else if (strcmp(argv[i], "--sign") == 0) {
            warnx_("signing is not supported");
            return 1;
        } else if (argv[i][0] == '-') {
            usage();
            return 1;
        }
    }
    if (doExpand == doCheck) {
        usage();
        return 1;
    }
    // in a folder the user cannot write (/Applications), expand in a private one and install from there
    char staging[PATH_MAX] = "";
    if (doExpand && pdai_needs_helper(".")) {
        const char *tmp = getenv("TMPDIR");

        for (int i = 1; i < argc; i++) {
            char *real;

            if (argv[i][0] != '-' && (real = realpath(argv[i], NULL)) != NULL)
                argv[i] = real;
        }
        snprintf(staging, sizeof(staging), "%s/xip.XXXXXX", tmp && tmp[0] == '/' ? tmp : "/tmp");
        if (mkdtemp(staging) == NULL || chdir(staging) != 0) {
            warnx_("cannot make a folder to expand in: %s", strerror(errno));
            return 1;
        }
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-')
            continue;
        n++;
        if ((doCheck ? check(argv[i]) : expand(argv[i], verify)) != 0)
            status = 1;
    }
    if (n == 0) {
        usage();
        return 1;
    }
    if (staging[0]) {
        // an archive that did not expand cleanly installs nothing
        if (status == 0)
            status = installStaged(staging);
        chdir("/");
        removeTree(staging);
    }
    return status;
}
