// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// plutil: check, print, convert and edit property lists, written from the public plutil(1) man page
// on top of CoreFoundation's property list API. JSON is read and written here, CoreFoundation does not.

#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum fmt { FMT_NONE, FMT_XML, FMT_BINARY, FMT_JSON, FMT_OPENSTEP, FMT_RAW };

static int silent;
static int human_json;

/* ---- helpers ---- */

static char *cfstr_dup(CFStringRef s)
{
    CFIndex len = CFStringGetLength(s);
    CFIndex max = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    char *buf = malloc((size_t)max);
    if (buf == NULL)
        abort();
    if (!CFStringGetCString(s, buf, max, kCFStringEncodingUTF8))
        buf[0] = 0;
    return buf;
}

static CFStringRef cfstr(const char *s)
{
    CFStringRef r = CFStringCreateWithCString(kCFAllocatorDefault, s, kCFStringEncodingUTF8);
    if (r == NULL)
        r = CFStringCreateWithCString(kCFAllocatorDefault, s, kCFStringEncodingISOLatin1);
    return r;
}

static int is_type(CFTypeRef v, CFTypeID t)
{
    return v != NULL && CFGetTypeID(v) == t;
}

static CFDataRef read_path(const char *path, char *err, size_t errlen)
{
    int fd = strcmp(path, "-") == 0 ? 0 : open(path, O_RDONLY);
    CFMutableDataRef d;
    unsigned char buf[65536];
    ssize_t n;

    if (fd < 0) {
        snprintf(err, errlen, "%s", strerror(errno));
        return NULL;
    }
    d = CFDataCreateMutable(kCFAllocatorDefault, 0);
    while ((n = read(fd, buf, sizeof(buf))) > 0)
        CFDataAppendBytes(d, buf, n);
    if (n < 0) {
        snprintf(err, errlen, "%s", strerror(errno));
        CFRelease(d);
        d = NULL;
    }
    if (fd != 0)
        close(fd);
    return d;
}

static int write_path(const char *path, const void *bytes, size_t len)
{
    int fd;
    size_t off = 0;

    if (strcmp(path, "-") == 0)
        fd = 1;
    else
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    while (off < len) {
        ssize_t n = write(fd, (const char *)bytes + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (fd != 1)
                close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    if (fd != 1)
        return close(fd);
    return 0;
}

/* ---- JSON reader ---- */

struct jp {
    const unsigned char *p, *end;
    char err[256];
};

static void jws(struct jp *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r'))
        j->p++;
}

static CFTypeRef jvalue(struct jp *j, int depth);

static int jhex4(struct jp *j, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        unsigned c;
        if (j->p >= j->end)
            return 0;
        c = *j->p++;
        if (c >= '0' && c <= '9')
            v = v * 16 + (c - '0');
        else if (c >= 'a' && c <= 'f')
            v = v * 16 + (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v = v * 16 + (c - 'A' + 10);
        else
            return 0;
    }
    *out = v;
    return 1;
}

static CFStringRef jstring(struct jp *j)
{
    CFMutableStringRef s = CFStringCreateMutable(kCFAllocatorDefault, 0);
    const unsigned char *run;

    j->p++; /* the opening quote */
    run = j->p;
    for (;;) {
        if (j->p >= j->end) {
            snprintf(j->err, sizeof(j->err), "unterminated string");
            CFRelease(s);
            return NULL;
        }
        if (*j->p == '"' || *j->p == '\\') {
            if (j->p > run) {
                CFStringRef part = CFStringCreateWithBytes(kCFAllocatorDefault, run, j->p - run, kCFStringEncodingUTF8, false);
                if (part == NULL) {
                    snprintf(j->err, sizeof(j->err), "invalid UTF-8 in string");
                    CFRelease(s);
                    return NULL;
                }
                CFStringAppend(s, part);
                CFRelease(part);
            }
            if (*j->p == '"') {
                j->p++;
                return s;
            }
            j->p++;
            if (j->p >= j->end)
                continue;
            {
                UniChar u[2];
                CFIndex nu = 1;
                unsigned c = *j->p++, h, l;
                switch (c) {
                case '"': u[0] = '"'; break;
                case '\\': u[0] = '\\'; break;
                case '/': u[0] = '/'; break;
                case 'b': u[0] = '\b'; break;
                case 'f': u[0] = '\f'; break;
                case 'n': u[0] = '\n'; break;
                case 'r': u[0] = '\r'; break;
                case 't': u[0] = '\t'; break;
                case 'u':
                    if (!jhex4(j, &h)) {
                        snprintf(j->err, sizeof(j->err), "invalid unicode escape");
                        CFRelease(s);
                        return NULL;
                    }
                    u[0] = (UniChar)h;
                    if (h >= 0xD800 && h < 0xDC00 && j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
                        j->p += 2;
                        if (!jhex4(j, &l)) {
                            snprintf(j->err, sizeof(j->err), "invalid unicode escape");
                            CFRelease(s);
                            return NULL;
                        }
                        u[1] = (UniChar)l;
                        nu = 2;
                    }
                    break;
                default:
                    snprintf(j->err, sizeof(j->err), "invalid escape character '%c'", c);
                    CFRelease(s);
                    return NULL;
                }
                CFStringAppendCharacters(s, u, nu);
            }
            run = j->p;
            continue;
        }
        if (*j->p < 0x20) {
            snprintf(j->err, sizeof(j->err), "control character in string");
            CFRelease(s);
            return NULL;
        }
        j->p++;
    }
}

static CFTypeRef jnumber(struct jp *j)
{
    const unsigned char *start = j->p;
    int isfloat = 0;
    char buf[128];

    if (j->p < j->end && *j->p == '-')
        j->p++;
    while (j->p < j->end && ((*j->p >= '0' && *j->p <= '9') || *j->p == '.' || *j->p == 'e' || *j->p == 'E' || *j->p == '+' || *j->p == '-')) {
        if (*j->p == '.' || *j->p == 'e' || *j->p == 'E')
            isfloat = 1;
        j->p++;
    }
    if (j->p - start == 0 || (size_t)(j->p - start) >= sizeof(buf)) {
        snprintf(j->err, sizeof(j->err), "invalid number");
        return NULL;
    }
    memcpy(buf, start, j->p - start);
    buf[j->p - start] = 0;
    if (!isfloat) {
        char *e;
        long long v;
        errno = 0;
        v = strtoll(buf, &e, 10);
        if (*e == 0 && errno == 0)
            return CFNumberCreate(kCFAllocatorDefault, kCFNumberLongLongType, &v);
    }
    {
        char *e;
        double d = strtod(buf, &e);
        if (*e != 0) {
            snprintf(j->err, sizeof(j->err), "invalid number '%s'", buf);
            return NULL;
        }
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &d);
    }
}

static int jword(struct jp *j, const char *w)
{
    size_t n = strlen(w);
    if ((size_t)(j->end - j->p) >= n && memcmp(j->p, w, n) == 0) {
        j->p += n;
        return 1;
    }
    return 0;
}

static CFTypeRef jvalue(struct jp *j, int depth)
{
    if (depth > 512) {
        snprintf(j->err, sizeof(j->err), "too deeply nested");
        return NULL;
    }
    jws(j);
    if (j->p >= j->end) {
        snprintf(j->err, sizeof(j->err), "unexpected end of input");
        return NULL;
    }
    switch (*j->p) {
    case '{': {
        CFMutableDictionaryRef d = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        j->p++;
        jws(j);
        if (j->p < j->end && *j->p == '}') {
            j->p++;
            return d;
        }
        for (;;) {
            CFStringRef k;
            CFTypeRef v;
            jws(j);
            if (j->p >= j->end || *j->p != '"') {
                snprintf(j->err, sizeof(j->err), "expected a string key");
                CFRelease(d);
                return NULL;
            }
            if ((k = jstring(j)) == NULL) {
                CFRelease(d);
                return NULL;
            }
            jws(j);
            if (j->p >= j->end || *j->p != ':') {
                snprintf(j->err, sizeof(j->err), "expected ':' after key");
                CFRelease(k);
                CFRelease(d);
                return NULL;
            }
            j->p++;
            if ((v = jvalue(j, depth + 1)) == NULL) {
                CFRelease(k);
                CFRelease(d);
                return NULL;
            }
            CFDictionarySetValue(d, k, v);
            CFRelease(k);
            CFRelease(v);
            jws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == '}') {
                j->p++;
                return d;
            }
            snprintf(j->err, sizeof(j->err), "expected ',' or '}' in object");
            CFRelease(d);
            return NULL;
        }
    }
    case '[': {
        CFMutableArrayRef a = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        j->p++;
        jws(j);
        if (j->p < j->end && *j->p == ']') {
            j->p++;
            return a;
        }
        for (;;) {
            CFTypeRef v = jvalue(j, depth + 1);
            if (v == NULL) {
                CFRelease(a);
                return NULL;
            }
            CFArrayAppendValue(a, v);
            CFRelease(v);
            jws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == ']') {
                j->p++;
                return a;
            }
            snprintf(j->err, sizeof(j->err), "expected ',' or ']' in array");
            CFRelease(a);
            return NULL;
        }
    }
    case '"':
        return jstring(j);
    case 't':
        if (jword(j, "true"))
            return CFRetain(kCFBooleanTrue);
        break;
    case 'f':
        if (jword(j, "false"))
            return CFRetain(kCFBooleanFalse);
        break;
    case 'n':
        if (jword(j, "null")) {
            snprintf(j->err, sizeof(j->err), "null is not a property list type");
            return NULL;
        }
        break;
    default:
        if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9'))
            return jnumber(j);
    }
    snprintf(j->err, sizeof(j->err), "unexpected character '%c'", *j->p);
    return NULL;
}

static CFTypeRef json_parse(const unsigned char *bytes, size_t len, char *err, size_t errlen)
{
    struct jp j = { bytes, bytes + len, "" };
    CFTypeRef v;

    if (len >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
        j.p += 3;
    v = jvalue(&j, 0);
    if (v != NULL) {
        jws(&j);
        if (j.p != j.end) {
            CFRelease(v);
            v = NULL;
            snprintf(j.err, sizeof(j.err), "garbage after the top-level value");
        }
    }
    if (v == NULL)
        snprintf(err, errlen, "JSON: %s at byte %ld", j.err, (long)(j.p - bytes));
    return v;
}

/* ---- parsing a file in any format ---- */

static int looks_like_json(const unsigned char *b, size_t n)
{
    size_t i = 0;
    if (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
        i = 3;
    while (i < n && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r'))
        i++;
    return i < n && (b[i] == '{' || b[i] == '[' || b[i] == '"');
}

static CFPropertyListRef parse_data(CFDataRef data, enum fmt *fmt, char *err, size_t errlen)
{
    CFErrorRef cferr = NULL;
    CFPropertyListFormat f = 0;
    const unsigned char *b = CFDataGetBytePtr(data);
    size_t n = (size_t)CFDataGetLength(data);
    CFPropertyListRef pl;

    err[0] = 0;
    if (n == 0) {
        snprintf(err, errlen, "Encountered unexpected EOF");
        return NULL;
    }
    if (looks_like_json(b, n)) {
        char jerr[256];
        pl = json_parse(b, n, jerr, sizeof(jerr));
        if (pl != NULL) {
            /* every valid JSON document here is also valid OpenStep text, prefer JSON for it */
            if (fmt)
                *fmt = FMT_JSON;
            {
                CFPropertyListRef m = CFPropertyListCreateDeepCopy(kCFAllocatorDefault, pl, kCFPropertyListMutableContainers);
                CFRelease(pl);
                return m;
            }
        }
        snprintf(err, errlen, "%s", jerr);
    }
    pl = CFPropertyListCreateWithData(kCFAllocatorDefault, data, kCFPropertyListMutableContainers, &f, &cferr);
    if (pl != NULL) {
        if (fmt)
            *fmt = f == kCFPropertyListBinaryFormat_v1_0 ? FMT_BINARY : f == kCFPropertyListOpenStepFormat ? FMT_OPENSTEP : FMT_XML;
        err[0] = 0;
        return pl;
    }
    if (err[0] == 0) {
        if (cferr != NULL) {
            /* the debug description names the line and the problem, the plain description only the error code */
            CFDictionaryRef info = CFErrorCopyUserInfo(cferr);
            CFTypeRef dbg = info ? CFDictionaryGetValue(info, CFSTR("NSDebugDescription")) : NULL;
            CFStringRef desc = is_type(dbg, CFStringGetTypeID()) ? CFRetain(dbg) : CFErrorCopyDescription(cferr);
            char *s = desc ? cfstr_dup(desc) : strdup("unknown error");
            snprintf(err, errlen, "%s", s);
            free(s);
            if (desc)
                CFRelease(desc);
            if (info)
                CFRelease(info);
        } else {
            snprintf(err, errlen, "the data is not a property list");
        }
    }
    if (cferr != NULL)
        CFRelease(cferr);
    return NULL;
}

static CFPropertyListRef load(const char *path, enum fmt *fmt, char *err, size_t errlen)
{
    CFDataRef d = read_path(path, err, errlen);
    CFPropertyListRef pl;
    if (d == NULL)
        return NULL;
    pl = parse_data(d, fmt, err, errlen);
    CFRelease(d);
    return pl;
}

/* ---- JSON writer ---- */

struct buf {
    char *p;
    size_t len, cap;
};

static void bput(struct buf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n + 1)
            cap *= 2;
        if ((b->p = realloc(b->p, cap)) == NULL)
            abort();
        b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}

static void bputs(struct buf *b, const char *s)
{
    bput(b, s, strlen(s));
}

static void bprintf(struct buf *b, const char *f, ...)
{
    char tmp[512];
    va_list ap;
    int n;
    va_start(ap, f);
    n = vsnprintf(tmp, sizeof(tmp), f, ap);
    va_end(ap);
    if (n > 0)
        bput(b, tmp, (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1);
}

static void indent(struct buf *b, int n, int width)
{
    for (int i = 0; i < n * width; i++)
        bput(b, " ", 1);
}

static void format_double(char *out, size_t len, double d)
{
    snprintf(out, len, "%.15g", d);
    if (strtod(out, NULL) != d)
        snprintf(out, len, "%.17g", d);
}

static void json_string(struct buf *b, CFStringRef s)
{
    char *u = cfstr_dup(s);
    bput(b, "\"", 1);
    for (unsigned char *c = (unsigned char *)u; *c; c++) {
        switch (*c) {
        case '"': bputs(b, "\\\""); break;
        case '\\': bputs(b, "\\\\"); break;
        case '/': bputs(b, "\\/"); break;
        case '\n': bputs(b, "\\n"); break;
        case '\r': bputs(b, "\\r"); break;
        case '\t': bputs(b, "\\t"); break;
        case '\b': bputs(b, "\\b"); break;
        case '\f': bputs(b, "\\f"); break;
        default:
            if (*c < 0x20)
                bprintf(b, "\\u%04x", *c);
            else
                bput(b, (char *)c, 1);
        }
    }
    bput(b, "\"", 1);
    free(u);
}

static CFArrayRef sorted_keys(CFDictionaryRef d)
{
    CFIndex n = CFDictionaryGetCount(d);
    const void **keys = malloc(sizeof(void *) * (n ? n : 1));
    CFMutableArrayRef a;
    CFDictionaryGetKeysAndValues(d, keys, NULL);
    a = CFArrayCreateMutable(kCFAllocatorDefault, n, &kCFTypeArrayCallBacks);
    for (CFIndex i = 0; i < n; i++)
        CFArrayAppendValue(a, keys[i]);
    free(keys);
    CFArraySortValues(a, CFRangeMake(0, n), (CFComparatorFunction)CFStringCompare, NULL);
    return a;
}

static int json_write(struct buf *b, CFTypeRef v, int depth, char *err, size_t errlen)
{
    const char *nl = human_json ? "\n" : "";
    if (is_type(v, CFDictionaryGetTypeID())) {
        CFArrayRef keys = sorted_keys(v);
        CFIndex n = CFArrayGetCount(keys);
        bput(b, "{", 1);
        bputs(b, n ? nl : "");
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef k = CFArrayGetValueAtIndex(keys, i);
            if (!is_type(k, CFStringGetTypeID())) {
                snprintf(err, errlen, "dictionary keys must be strings");
                CFRelease(keys);
                return -1;
            }
            if (human_json)
                indent(b, depth + 1, 2);
            json_string(b, k);
            bputs(b, human_json ? " : " : ":");
            if (json_write(b, CFDictionaryGetValue(v, k), depth + 1, err, errlen) < 0) {
                CFRelease(keys);
                return -1;
            }
            if (i + 1 < n)
                bput(b, ",", 1);
            bputs(b, nl);
        }
        if (human_json && n)
            indent(b, depth, 2);
        bput(b, "}", 1);
        CFRelease(keys);
    } else if (is_type(v, CFArrayGetTypeID())) {
        CFIndex n = CFArrayGetCount(v);
        bput(b, "[", 1);
        bputs(b, n ? nl : "");
        for (CFIndex i = 0; i < n; i++) {
            if (human_json)
                indent(b, depth + 1, 2);
            if (json_write(b, CFArrayGetValueAtIndex(v, i), depth + 1, err, errlen) < 0)
                return -1;
            if (i + 1 < n)
                bput(b, ",", 1);
            bputs(b, nl);
        }
        if (human_json && n)
            indent(b, depth, 2);
        bput(b, "]", 1);
    } else if (is_type(v, CFStringGetTypeID())) {
        json_string(b, v);
    } else if (is_type(v, CFBooleanGetTypeID())) {
        bputs(b, CFBooleanGetValue(v) ? "true" : "false");
    } else if (is_type(v, CFNumberGetTypeID())) {
        if (CFNumberIsFloatType(v)) {
            double d;
            char tmp[64];
            CFNumberGetValue(v, kCFNumberDoubleType, &d);
            if (!isfinite(d)) {
                snprintf(err, errlen, "invalid number for JSON (not finite)");
                return -1;
            }
            format_double(tmp, sizeof(tmp), d);
            bputs(b, tmp);
        } else {
            long long l;
            CFNumberGetValue(v, kCFNumberLongLongType, &l);
            bprintf(b, "%lld", l);
        }
    } else {
        snprintf(err, errlen, "invalid object in plist for destination format");
        return -1;
    }
    return 0;
}

/* ---- serialising to any format ---- */

static CFDataRef serialise(CFPropertyListRef pl, enum fmt fmt, char *err, size_t errlen)
{
    if (fmt == FMT_JSON) {
        struct buf b = { 0 };
        CFDataRef d;
        if (!is_type(pl, CFDictionaryGetTypeID()) && !is_type(pl, CFArrayGetTypeID())) {
            snprintf(err, errlen, "invalid object in plist for destination format");
            return NULL;
        }
        if (json_write(&b, pl, 0, err, errlen) < 0) {
            free(b.p);
            return NULL;
        }
        if (human_json)
            bputs(&b, "\n");
        d = CFDataCreate(kCFAllocatorDefault, (const UInt8 *)b.p, (CFIndex)b.len);
        free(b.p);
        return d;
    } else {
        CFErrorRef cferr = NULL;
        CFDataRef d = CFPropertyListCreateData(kCFAllocatorDefault, pl,
            fmt == FMT_BINARY ? kCFPropertyListBinaryFormat_v1_0 : kCFPropertyListXMLFormat_v1_0, 0, &cferr);
        if (d == NULL) {
            if (cferr != NULL) {
                CFStringRef desc = CFErrorCopyDescription(cferr);
                char *s = desc ? cfstr_dup(desc) : strdup("cannot serialise");
                snprintf(err, errlen, "%s", s);
                free(s);
                if (desc)
                    CFRelease(desc);
                CFRelease(cferr);
            } else {
                snprintf(err, errlen, "invalid object in plist for destination format");
            }
        }
        return d;
    }
}

/* ---- -p printing ---- */

static void date_string(CFDateRef date, char *out, size_t len)
{
    double t = CFDateGetAbsoluteTime(date) + kCFAbsoluteTimeIntervalSince1970;
    time_t tt = (time_t)floor(t);
    struct tm tm;
    gmtime_r(&tt, &tm);
    strftime(out, len, "%Y-%m-%d %H:%M:%S +0000", &tm);
}

static void pprint(struct buf *b, CFTypeRef v, int depth)
{
    if (is_type(v, CFDictionaryGetTypeID())) {
        CFArrayRef keys = sorted_keys(v);
        CFIndex n = CFArrayGetCount(keys);
        bputs(b, "{\n");
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef k = CFArrayGetValueAtIndex(keys, i);
            indent(b, depth + 1, 2);
            if (is_type(k, CFStringGetTypeID()))
                json_string(b, k);
            else
                pprint(b, k, depth + 1);
            bputs(b, " => ");
            pprint(b, CFDictionaryGetValue(v, k), depth + 1);
            bputs(b, "\n");
        }
        indent(b, depth, 2);
        bputs(b, "}");
        CFRelease(keys);
    } else if (is_type(v, CFArrayGetTypeID())) {
        CFIndex n = CFArrayGetCount(v);
        bputs(b, "[\n");
        for (CFIndex i = 0; i < n; i++) {
            indent(b, depth + 1, 2);
            bprintf(b, "%ld => ", (long)i);
            pprint(b, CFArrayGetValueAtIndex(v, i), depth + 1);
            bputs(b, "\n");
        }
        indent(b, depth, 2);
        bputs(b, "]");
    } else if (is_type(v, CFStringGetTypeID())) {
        char *s = cfstr_dup(v);
        bputs(b, "\"");
        bputs(b, s);
        bputs(b, "\"");
        free(s);
    } else if (is_type(v, CFBooleanGetTypeID())) {
        bputs(b, CFBooleanGetValue(v) ? "true" : "false");
    } else if (is_type(v, CFNumberGetTypeID())) {
        if (CFNumberIsFloatType(v)) {
            double d;
            char tmp[64];
            CFNumberGetValue(v, kCFNumberDoubleType, &d);
            format_double(tmp, sizeof(tmp), d);
            bputs(b, tmp);
        } else {
            long long l;
            CFNumberGetValue(v, kCFNumberLongLongType, &l);
            bprintf(b, "%lld", l);
        }
    } else if (is_type(v, CFDateGetTypeID())) {
        char tmp[64];
        date_string(v, tmp, sizeof(tmp));
        bputs(b, tmp);
    } else if (is_type(v, CFDataGetTypeID())) {
        CFIndex n = CFDataGetLength(v);
        const UInt8 *p = CFDataGetBytePtr(v);
        CFIndex shown = n > 24 ? 24 : n;
        bprintf(b, "{length = %ld, bytes = 0x", (long)n);
        for (CFIndex i = 0; i < shown; i++) {
            if (n > 24 && i == 16) {
                bputs(b, " ... ");
                for (CFIndex k = n - 8; k < n; k++)
                    bprintf(b, "%02x", p[k]);
                break;
            }
            bprintf(b, "%02x", p[i]);
        }
        bputs(b, "}");
    } else {
        bputs(b, "<unknown>");
    }
}

/* ---- key paths ---- */

/* splits a key path at unescaped dots, "a\.b.c" is "a.b" then "c" */
static char **split_keypath(const char *kp, int *count)
{
    size_t len = strlen(kp);
    char **parts = calloc(len + 2, sizeof(char *));
    char *cur = malloc(len + 1);
    size_t cl = 0;
    int n = 0;

    for (const char *p = kp;; p++) {
        if (*p == '\\' && p[1] != 0) {
            cur[cl++] = *++p;
            continue;
        }
        if (*p == '.' || *p == 0) {
            cur[cl] = 0;
            parts[n++] = strdup(cur);
            cl = 0;
            if (*p == 0)
                break;
            continue;
        }
        cur[cl++] = *p;
    }
    free(cur);
    *count = n;
    return parts;
}

static void free_parts(char **parts, int n)
{
    for (int i = 0; i < n; i++)
        free(parts[i]);
    free(parts);
}

static int parse_index(const char *s, CFIndex *out)
{
    char *e;
    long v;
    if (*s == 0)
        return 0;
    errno = 0;
    v = strtol(s, &e, 10);
    if (*e != 0 || errno != 0 || v < 0)
        return 0;
    *out = v;
    return 1;
}

/* walks one step, NULL when the step is missing */
static CFTypeRef step(CFTypeRef container, const char *part)
{
    if (is_type(container, CFDictionaryGetTypeID())) {
        CFStringRef k = cfstr(part);
        CFTypeRef v = CFDictionaryGetValue(container, k);
        CFRelease(k);
        return v;
    }
    if (is_type(container, CFArrayGetTypeID())) {
        CFIndex i;
        if (!parse_index(part, &i) || i >= CFArrayGetCount(container))
            return NULL;
        return CFArrayGetValueAtIndex(container, i);
    }
    return NULL;
}

static CFTypeRef walk(CFTypeRef root, char **parts, int n)
{
    CFTypeRef cur = root;
    for (int i = 0; i < n && cur != NULL; i++)
        cur = step(cur, parts[i]);
    return cur;
}

/* ---- values from the command line ---- */

static CFDataRef base64_decode(const char *s)
{
    static const char *tab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    CFMutableDataRef d = CFDataCreateMutable(kCFAllocatorDefault, 0);
    unsigned v = 0;
    int bits = 0;
    for (; *s; s++) {
        const char *p;
        if (*s == '=' || *s == ' ' || *s == '\n' || *s == '\r' || *s == '\t')
            continue;
        if ((p = strchr(tab, *s)) == NULL) {
            CFRelease(d);
            return NULL;
        }
        v = (v << 6) | (unsigned)(p - tab);
        bits += 6;
        if (bits >= 8) {
            UInt8 c = (UInt8)(v >> (bits - 8));
            bits -= 8;
            CFDataAppendBytes(d, &c, 1);
        }
    }
    return d;
}

static CFDateRef parse_date(const char *s)
{
    /* YYYY-MM-DD, then an optional time after a 'T' or a space, then an optional zone that must be UTC */
    struct tm tm;
    int y, mo, d, h = 0, mi = 0, sec = 0, n = 0;
    time_t t;

    memset(&tm, 0, sizeof(tm));
    if (sscanf(s, "%d-%d-%d%n", &y, &mo, &d, &n) < 3)
        return NULL;
    s += n;
    if (*s == 'T' || *s == ' ') {
        n = 0;
        if (sscanf(s + 1, "%d:%d:%d%n", &h, &mi, &sec, &n) < 3)
            return NULL;
        s += 1 + n;
    }
    while (*s == ' ')
        s++;
    if (*s != 0 && strcmp(s, "Z") != 0 && strcmp(s, "+0000") != 0 && strcmp(s, "GMT") != 0 && strcmp(s, "UTC") != 0)
        return NULL;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60)
        return NULL;
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = sec;
    t = timegm(&tm);
    return CFDateCreate(kCFAllocatorDefault, (double)t - kCFAbsoluteTimeIntervalSince1970);
}

static CFTypeRef make_value(const char *type, const char *val, char *err, size_t errlen)
{
    char *e;
    if (strcmp(type, "-string") == 0)
        return cfstr(val);
    if (strcmp(type, "-integer") == 0) {
        long long l;
        errno = 0;
        l = strtoll(val, &e, 0);
        if (*val == 0 || *e != 0 || errno) {
            snprintf(err, errlen, "'%s' is not a valid integer", val);
            return NULL;
        }
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberLongLongType, &l);
    }
    if (strcmp(type, "-float") == 0) {
        double d = strtod(val, &e);
        if (*val == 0 || *e != 0) {
            snprintf(err, errlen, "'%s' is not a valid float", val);
            return NULL;
        }
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &d);
    }
    if (strcmp(type, "-bool") == 0) {
        if (!strcasecmp(val, "YES") || !strcasecmp(val, "true") || !strcmp(val, "1"))
            return CFRetain(kCFBooleanTrue);
        if (!strcasecmp(val, "NO") || !strcasecmp(val, "false") || !strcmp(val, "0"))
            return CFRetain(kCFBooleanFalse);
        snprintf(err, errlen, "'%s' is not a valid bool (YES, NO, true, false)", val);
        return NULL;
    }
    if (strcmp(type, "-date") == 0) {
        CFDateRef d = parse_date(val);
        if (d == NULL)
            snprintf(err, errlen, "'%s' is not a valid date, use YYYY-MM-DDTHH:MM:SSZ", val);
        return d;
    }
    if (strcmp(type, "-data") == 0) {
        CFDataRef d = base64_decode(val);
        if (d == NULL)
            snprintf(err, errlen, "'%s' is not valid base64 data", val);
        return d;
    }
    if (strcmp(type, "-xml") == 0 || strcmp(type, "-json") == 0) {
        CFDataRef d = CFDataCreate(kCFAllocatorDefault, (const UInt8 *)val, (CFIndex)strlen(val));
        CFTypeRef v;
        if (strcmp(type, "-json") == 0) {
            CFTypeRef t = json_parse((const unsigned char *)val, strlen(val), err, errlen);
            v = t ? CFPropertyListCreateDeepCopy(kCFAllocatorDefault, t, kCFPropertyListMutableContainers) : NULL;
            if (t)
                CFRelease(t);
        } else {
            CFErrorRef cferr = NULL;
            v = CFPropertyListCreateWithData(kCFAllocatorDefault, d, kCFPropertyListMutableContainers, NULL, &cferr);
            if (v == NULL)
                snprintf(err, errlen, "the -xml value is not a valid property list");
            if (cferr)
                CFRelease(cferr);
        }
        CFRelease(d);
        return v;
    }
    snprintf(err, errlen, "unknown type %s", type);
    return NULL;
}

/* ---- commands ---- */

static void usage(FILE *f)
{
    fprintf(f,
        "plutil [command_option] [other_options] file...\n"
        "The file '-' means stdin\n"
        "Command options are (-lint is the default):\n"
        " -help                         show this message and exit\n"
        " -lint                         check the property list files for syntax errors\n"
        " -convert fmt                  rewrite property list files in format\n"
        "                               fmt is one of: xml1 binary1 json\n"
        " -p                            print property list in a human-readable fashion\n"
        "                               (not for machine parsing! this 'format' is not stable)\n"
        " -insert keypath -type value   insert a value into the property list before writing it out\n"
        "                               keypath is a key-value coding key path, with one extension:\n"
        "                               a numerical path component applied to an array will act on\n"
        "                               the object at that index in the array or insert it into the\n"
        "                               array if the numerical path component is the last one in the\n"
        "                               key path\n"
        "                               type is one of: bool, integer, float, date, string, data, xml, json\n"
        "                               -array and -dictionary insert an empty container\n"
        "                               -append with -insert appends to the array at keypath\n"
        " -replace keypath -type value  same as -insert, but replaces an existing value\n"
        " -remove keypath               removes the value at 'keypath' from the property list\n"
        " -extract keypath fmt          outputs the value at 'keypath' in the property list as a new\n"
        "                               plist of type 'fmt', or raw for a string, number, bool, date or\n"
        "                               data value\n"
        " -type keypath                 prints the type of the value at keypath\n"
        "Other options are (not all are applicable to all commands):\n"
        " -s                            be silent on success\n"
        " -o path                       specify alternate file path name for result,\n"
        "                               the -o option is used with -convert, and is only\n"
        "                               useful with one file argument (last file overwrites),\n"
        "                               the path '-' means stdout\n"
        " -e extension                  specify alternate extension for converted files\n"
        " -r                            if writing JSON, output in human-readable form\n"
        " -n                            prevent printing a terminating newline if it is not part of the format,\n"
        "                               such as with raw\n"
        " --                            specifies that all further arguments are file names\n");
}

static enum fmt fmt_named(const char *s)
{
    if (!strcmp(s, "xml1"))
        return FMT_XML;
    if (!strcmp(s, "binary1"))
        return FMT_BINARY;
    if (!strcmp(s, "json"))
        return FMT_JSON;
    if (!strcmp(s, "raw"))
        return FMT_RAW;
    return FMT_NONE;
}

static const char *type_name(CFTypeRef v)
{
    if (is_type(v, CFDictionaryGetTypeID())) return "dictionary";
    if (is_type(v, CFArrayGetTypeID())) return "array";
    if (is_type(v, CFStringGetTypeID())) return "string";
    if (is_type(v, CFBooleanGetTypeID())) return "bool";
    if (is_type(v, CFNumberGetTypeID())) return CFNumberIsFloatType(v) ? "float" : "integer";
    if (is_type(v, CFDateGetTypeID())) return "date";
    if (is_type(v, CFDataGetTypeID())) return "data";
    return "unknown";
}

static char *output_path(const char *in, const char *opath, const char *ext)
{
    char *out;
    if (opath != NULL)
        return strdup(opath);
    if (ext == NULL || strcmp(in, "-") == 0)
        return strdup(in);
    {
        const char *slash = strrchr(in, '/');
        const char *dot = strrchr(in, '.');
        size_t base = (dot != NULL && (slash == NULL || dot > slash)) ? (size_t)(dot - in) : strlen(in);
        out = malloc(base + strlen(ext) + 2);
        memcpy(out, in, base);
        out[base] = '.';
        strcpy(out + base + 1, ext);
    }
    return out;
}

static int save(const char *file, const char *path, CFPropertyListRef pl, enum fmt fmt)
{
    char err[512];
    CFDataRef d = serialise(pl, fmt, err, sizeof(err));
    if (d == NULL) {
        fprintf(stderr, "%s: %s\n", file, err);
        return 1;
    }
    if (write_path(path, CFDataGetBytePtr(d), (size_t)CFDataGetLength(d)) < 0) {
        fprintf(stderr, "%s: cannot write %s: %s\n", file, path, strerror(errno));
        CFRelease(d);
        return 1;
    }
    CFRelease(d);
    return 0;
}

static int raw_print(CFTypeRef v, int newline, const char *path)
{
    struct buf b = { 0 };
    int r = 0;
    if (is_type(v, CFStringGetTypeID())) {
        char *s = cfstr_dup(v);
        bputs(&b, s);
        free(s);
    } else if (is_type(v, CFBooleanGetTypeID())) {
        bputs(&b, CFBooleanGetValue(v) ? "true" : "false");
    } else if (is_type(v, CFNumberGetTypeID())) {
        pprint(&b, v, 0);
    } else if (is_type(v, CFDateGetTypeID())) {
        double t = CFDateGetAbsoluteTime(v) + kCFAbsoluteTimeIntervalSince1970;
        time_t tt = (time_t)floor(t);
        struct tm tm;
        char tmp[64];
        gmtime_r(&tt, &tm);
        strftime(tmp, sizeof(tmp), "%Y-%m-%dT%H:%M:%SZ", &tm);
        bputs(&b, tmp);
    } else if (is_type(v, CFDataGetTypeID())) {
        static const char *tab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const UInt8 *p = CFDataGetBytePtr(v);
        CFIndex n = CFDataGetLength(v);
        for (CFIndex i = 0; i < n; i += 3) {
            unsigned x = (unsigned)p[i] << 16 | (i + 1 < n ? (unsigned)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
            char q[4] = { tab[x >> 18 & 63], tab[x >> 12 & 63], i + 1 < n ? tab[x >> 6 & 63] : '=', i + 2 < n ? tab[x & 63] : '=' };
            bput(&b, q, 4);
        }
    } else if (is_type(v, CFArrayGetTypeID())) {
        bprintf(&b, "%ld", (long)CFArrayGetCount(v));
    } else if (is_type(v, CFDictionaryGetTypeID())) {
        CFArrayRef keys = sorted_keys(v);
        for (CFIndex i = 0; i < CFArrayGetCount(keys); i++) {
            char *s = cfstr_dup(CFArrayGetValueAtIndex(keys, i));
            if (i)
                bputs(&b, "\n");
            bprintf(&b, "\"%s\"", s);
            free(s);
        }
        CFRelease(keys);
    }
    if (newline)
        bputs(&b, "\n");
    if (write_path(path, b.p ? b.p : "", b.len) < 0)
        r = 1;
    free(b.p);
    return r;
}

enum cmd { CMD_LINT, CMD_CONVERT, CMD_PRINT, CMD_INSERT, CMD_REPLACE, CMD_REMOVE, CMD_EXTRACT, CMD_TYPE };

int main(int argc, char **argv)
{
    enum cmd cmd = CMD_LINT;
    enum fmt target = FMT_NONE;
    const char *keypath = NULL, *vtype = NULL, *value = NULL, *opath = NULL, *ext = NULL, *expect = NULL;
    int append = 0, newline = 1, i, status = 0, nfiles = 0;
    char **files = calloc((size_t)argc + 1, sizeof(char *));

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++)
                files[nfiles++] = argv[i];
            break;
        } else if (!strcmp(a, "-help") || !strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage(stdout);
            return 0;
        } else if (!strcmp(a, "-lint")) {
            cmd = CMD_LINT;
        } else if (!strcmp(a, "-p")) {
            cmd = CMD_PRINT;
        } else if (!strcmp(a, "-s")) {
            silent = 1;
        } else if (!strcmp(a, "-r")) {
            human_json = 1;
        } else if (!strcmp(a, "-n")) {
            newline = 0;
        } else if (!strcmp(a, "-append")) {
            append = 1;
        } else if (!strcmp(a, "-convert") || !strcmp(a, "-o") || !strcmp(a, "-e") || !strcmp(a, "-remove") || !strcmp(a, "-type")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Missing argument for %s.\n", a);
                return 1;
            }
            if (!strcmp(a, "-convert")) {
                cmd = CMD_CONVERT;
                if ((target = fmt_named(argv[++i])) == FMT_NONE || target == FMT_RAW) {
                    fprintf(stderr, "Unknown format specifier: %s\n", argv[i]);
                    return 1;
                }
            } else if (!strcmp(a, "-o")) {
                opath = argv[++i];
            } else if (!strcmp(a, "-e")) {
                ext = argv[++i];
            } else if (!strcmp(a, "-remove")) {
                cmd = CMD_REMOVE;
                keypath = argv[++i];
            } else {
                cmd = CMD_TYPE;
                keypath = argv[++i];
                /* -type keypath -expect type */
                if (i + 2 < argc && !strcmp(argv[i + 1], "-expect")) {
                    expect = argv[i + 2];
                    i += 2;
                }
            }
        } else if (!strcmp(a, "-insert") || !strcmp(a, "-replace")) {
            cmd = !strcmp(a, "-insert") ? CMD_INSERT : CMD_REPLACE;
            if (i + 2 >= argc) {
                fprintf(stderr, "Missing argument for %s.\n", a);
                return 1;
            }
            keypath = argv[++i];
            vtype = argv[++i];
            if (!strcmp(vtype, "-array") || !strcmp(vtype, "-dictionary")) {
                value = NULL;
            } else {
                if (i + 1 >= argc) {
                    fprintf(stderr, "Missing value for %s.\n", a);
                    return 1;
                }
                value = argv[++i];
            }
            if (i + 1 < argc && !strcmp(argv[i + 1], "-append")) {
                append = 1;
                i++;
            }
        } else if (!strcmp(a, "-extract")) {
            cmd = CMD_EXTRACT;
            if (i + 2 >= argc) {
                fprintf(stderr, "Missing argument for -extract.\n");
                return 1;
            }
            keypath = argv[++i];
            if ((target = fmt_named(argv[++i])) == FMT_NONE) {
                fprintf(stderr, "Unknown format specifier: %s\n", argv[i]);
                return 1;
            }
            if (i + 2 < argc && !strcmp(argv[i + 1], "-expect")) {
                expect = argv[i + 2];
                i += 2;
            }
        } else if (a[0] == '-' && a[1] != 0) {
            fprintf(stderr, "unrecognized option: %s\n", a);
            usage(stderr);
            return 1;
        } else {
            files[nfiles++] = argv[i];
        }
    }
    if (nfiles == 0) {
        fprintf(stderr, "No files specified.\n");
        usage(stderr);
        return 1;
    }

    for (int f = 0; f < nfiles; f++) {
        const char *file = files[f];
        char err[512];
        enum fmt fmt = FMT_NONE;
        CFPropertyListRef pl = load(file, &fmt, err, sizeof(err));

        if (pl == NULL) {
            if (cmd == CMD_LINT)
                fprintf(stderr, "%s: %s\n", file, err);
            else
                fprintf(stderr, "%s: Property List error: %s\n", file, err);
            status = 1;
            continue;
        }

        switch (cmd) {
        case CMD_LINT:
            if (!silent)
                printf("%s: OK\n", file);
            break;
        case CMD_PRINT: {
            struct buf b = { 0 };
            pprint(&b, pl, 0);
            bputs(&b, "\n");
            fwrite(b.p, 1, b.len, stdout);
            free(b.p);
            break;
        }
        case CMD_CONVERT: {
            char *out = output_path(file, opath, ext);
            if (save(file, out, pl, target))
                status = 1;
            free(out);
            break;
        }
        case CMD_TYPE: {
            int n;
            char **parts = split_keypath(keypath, &n);
            CFTypeRef v = walk(pl, parts, n);
            free_parts(parts, n);
            if (v == NULL) {
                fprintf(stderr, "%s: Could not extract value, error: No value at that key path or invalid key path: %s\n", file, keypath);
                status = 1;
            } else if (expect != NULL && strcmp(expect, type_name(v)) != 0) {
                fprintf(stderr, "%s: Value at [%s] expected to be %s but is %s\n", file, keypath, expect, type_name(v));
                status = 1;
            } else {
                printf("%s%s", type_name(v), newline ? "\n" : "");
            }
            break;
        }
        case CMD_EXTRACT: {
            int n;
            char **parts = split_keypath(keypath, &n);
            CFTypeRef v = walk(pl, parts, n);
            free_parts(parts, n);
            if (v == NULL) {
                fprintf(stderr, "%s: Could not extract value, error: No value at that key path or invalid key path: %s\n", file, keypath);
                status = 1;
                break;
            }
            if (expect != NULL && strcmp(expect, type_name(v)) != 0) {
                fprintf(stderr, "%s: Value at [%s] expected to be %s but is %s\n", file, keypath, expect, type_name(v));
                status = 1;
                break;
            }
            if (target == FMT_RAW) {
                status |= raw_print(v, newline, opath ? opath : "-");
            } else {
                char *out = output_path(file, opath, ext);
                status |= save(file, out, v, target);
                free(out);
            }
            break;
        }
        case CMD_INSERT:
        case CMD_REPLACE:
        case CMD_REMOVE: {
            int n;
            char **parts = split_keypath(keypath, &n);
            CFTypeRef parent, nv = NULL;
            const char *last = parts[n - 1];
            int bad = 0;

            if (cmd != CMD_REMOVE) {
                if (!strcmp(vtype, "-array"))
                    nv = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
                else if (!strcmp(vtype, "-dictionary"))
                    nv = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
                else
                    nv = make_value(vtype, value, err, sizeof(err));
                if (nv == NULL) {
                    fprintf(stderr, "%s: Could not modify plist, error: %s\n", file, err);
                    free_parts(parts, n);
                    status = 1;
                    break;
                }
            }
            if (append) {
                /* -append: the key path names the array itself */
                CFTypeRef arr = walk(pl, parts, n);
                if (!is_type(arr, CFArrayGetTypeID())) {
                    fprintf(stderr, "%s: Could not modify plist, error: Value at [%s] is not an array\n", file, keypath);
                    bad = 1;
                } else {
                    CFArrayAppendValue((CFMutableArrayRef)arr, nv);
                }
            } else {
                parent = walk(pl, parts, n - 1);
                if (is_type(parent, CFDictionaryGetTypeID())) {
                    CFStringRef k = cfstr(last);
                    int exists = CFDictionaryContainsKey(parent, k);
                    if (cmd == CMD_INSERT && exists) {
                        fprintf(stderr, "%s: Could not modify plist, error: Value already exists at key path %s\n", file, keypath);
                        bad = 1;
                    } else if (cmd == CMD_REMOVE && !exists) {
                        fprintf(stderr, "%s: Could not modify plist, error: No value to remove at key path %s\n", file, keypath);
                        bad = 1;
                    } else if (cmd == CMD_REMOVE) {
                        CFDictionaryRemoveValue((CFMutableDictionaryRef)parent, k);
                    } else {
                        CFDictionarySetValue((CFMutableDictionaryRef)parent, k, nv);
                    }
                    CFRelease(k);
                } else if (is_type(parent, CFArrayGetTypeID())) {
                    CFIndex idx, cnt = CFArrayGetCount(parent);
                    if (!parse_index(last, &idx)) {
                        fprintf(stderr, "%s: Could not modify plist, error: '%s' is not an array index\n", file, last);
                        bad = 1;
                    } else if (cmd == CMD_INSERT) {
                        if (idx > cnt) {
                            fprintf(stderr, "%s: Could not modify plist, error: index %ld out of bounds\n", file, (long)idx);
                            bad = 1;
                        } else {
                            CFArrayInsertValueAtIndex((CFMutableArrayRef)parent, idx, nv);
                        }
                    } else if (idx >= cnt) {
                        if (cmd == CMD_REPLACE && idx == cnt) {
                            CFArrayAppendValue((CFMutableArrayRef)parent, nv);
                        } else {
                            fprintf(stderr, "%s: Could not modify plist, error: index %ld out of bounds\n", file, (long)idx);
                            bad = 1;
                        }
                    } else if (cmd == CMD_REMOVE) {
                        CFArrayRemoveValueAtIndex((CFMutableArrayRef)parent, idx);
                    } else {
                        CFArraySetValueAtIndex((CFMutableArrayRef)parent, idx, nv);
                    }
                } else {
                    fprintf(stderr, "%s: Could not modify plist, error: No value at that key path or invalid key path: %s\n", file, keypath);
                    bad = 1;
                }
            }
            if (nv)
                CFRelease(nv);
            free_parts(parts, n);
            if (bad) {
                status = 1;
                break;
            }
            {
                /* written back in the format it was read in, OpenStep text becomes XML */
                char *out = output_path(file, opath, ext);
                enum fmt wf = fmt == FMT_OPENSTEP ? FMT_XML : fmt;
                status |= save(file, out, pl, wf);
                free(out);
            }
            break;
        }
        }
        CFRelease(pl);
    }
    free(files);
    return status;
}
