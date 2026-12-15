// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "plistcommon.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

char *pl_cstr(CFStringRef s)
{
    CFIndex len, max;
    char *buf;

    if (s == NULL)
        return strdup("");
    len = CFStringGetLength(s);
    max = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    buf = malloc((size_t)max);
    if (buf == NULL)
        return NULL;
    if (!CFStringGetCString(s, buf, max, kCFStringEncodingUTF8))
        buf[0] = 0;
    return buf;
}

CFStringRef pl_cfstr(const char *s)
{
    return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

CFDataRef pl_read_file(const char *path)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    CFMutableDataRef data;
    UInt8 buf[65536];
    size_t n;

    if (f == NULL)
        return NULL;
    data = CFDataCreateMutable(NULL, 0);
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        CFDataAppendBytes(data, buf, (CFIndex)n);
    if (f != stdin)
        fclose(f);
    return data;
}

int pl_write_file(const char *path, CFDataRef data)
{
    FILE *f;
    size_t len = (size_t)CFDataGetLength(data);
    int ok;

    if (strcmp(path, "-") == 0) {
        ok = fwrite(CFDataGetBytePtr(data), 1, len, stdout) == len;
        fflush(stdout);
        return ok ? 0 : -1;
    }
    f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    ok = fwrite(CFDataGetBytePtr(data), 1, len, f) == len;
    if (fclose(f) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

// JSON in, for plutil: CF reads xml1, binary1 and openstep but not JSON
struct jp { const char *p, *end; };

static void jp_ws(struct jp *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r'))
        j->p++;
}

static CFTypeRef jp_value(struct jp *j, int depth);

static void put_utf8(char *out, size_t *n, unsigned long c)
{
    if (c < 0x80) {
        out[(*n)++] = (char)c;
    } else if (c < 0x800) {
        out[(*n)++] = (char)(0xc0 | c >> 6);
        out[(*n)++] = (char)(0x80 | (c & 0x3f));
    } else if (c < 0x10000) {
        out[(*n)++] = (char)(0xe0 | c >> 12);
        out[(*n)++] = (char)(0x80 | ((c >> 6) & 0x3f));
        out[(*n)++] = (char)(0x80 | (c & 0x3f));
    } else {
        out[(*n)++] = (char)(0xf0 | c >> 18);
        out[(*n)++] = (char)(0x80 | ((c >> 12) & 0x3f));
        out[(*n)++] = (char)(0x80 | ((c >> 6) & 0x3f));
        out[(*n)++] = (char)(0x80 | (c & 0x3f));
    }
}

static int jp_hex4(struct jp *j, unsigned long *v)
{
    *v = 0;
    for (int i = 0; i < 4; i++, j->p++) {
        if (j->p >= j->end || !isxdigit((unsigned char)*j->p))
            return 0;
        *v = *v << 4 | (unsigned long)(isdigit((unsigned char)*j->p) ? *j->p - '0' : tolower((unsigned char)*j->p) - 'a' + 10);
    }
    return 1;
}

static CFStringRef jp_string(struct jp *j)
{
    char *out = malloc((size_t)(j->end - j->p) + 1);
    size_t n = 0;
    CFStringRef s;

    j->p++;
    while (j->p < j->end && *j->p != '"') {
        if ((unsigned char)*j->p < 0x20)
            goto bad;
        if (*j->p != '\\') {
            out[n++] = *j->p++;
            continue;
        }
        if (++j->p >= j->end)
            goto bad;
        switch (*j->p++) {
        case '"': out[n++] = '"'; break;
        case '\\': out[n++] = '\\'; break;
        case '/': out[n++] = '/'; break;
        case 'b': out[n++] = '\b'; break;
        case 'f': out[n++] = '\f'; break;
        case 'n': out[n++] = '\n'; break;
        case 'r': out[n++] = '\r'; break;
        case 't': out[n++] = '\t'; break;
        case 'u': {
            unsigned long c, lo;
            if (!jp_hex4(j, &c))
                goto bad;
            if (c >= 0xd800 && c < 0xdc00 && j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
                j->p += 2;
                if (!jp_hex4(j, &lo) || lo < 0xdc00 || lo > 0xdfff)
                    goto bad;
                c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
            }
            put_utf8(out, &n, c);
            break;
        }
        default:
            goto bad;
        }
    }
    if (j->p >= j->end)
        goto bad;
    j->p++;
    out[n] = 0;
    s = pl_cfstr(out);
    free(out);
    return s;
bad:
    free(out);
    return NULL;
}

static CFTypeRef jp_value(struct jp *j, int depth)
{
    jp_ws(j);
    if (j->p >= j->end || depth > 512)
        return NULL;
    if (*j->p == '"')
        return jp_string(j);
    if (*j->p == '{') {
        CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
            &kCFTypeDictionaryValueCallBacks);
        j->p++;
        jp_ws(j);
        if (j->p < j->end && *j->p == '}') {
            j->p++;
            return d;
        }
        for (;;) {
            CFStringRef k;
            CFTypeRef v;
            jp_ws(j);
            if (j->p >= j->end || *j->p != '"' || (k = jp_string(j)) == NULL)
                break;
            jp_ws(j);
            if (j->p >= j->end || *j->p != ':') {
                CFRelease(k);
                break;
            }
            j->p++;
            v = jp_value(j, depth + 1);
            if (v == NULL) {
                CFRelease(k);
                break;
            }
            CFDictionarySetValue(d, k, v);
            CFRelease(k);
            CFRelease(v);
            jp_ws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == '}') {
                j->p++;
                return d;
            }
            break;
        }
        CFRelease(d);
        return NULL;
    }
    if (*j->p == '[') {
        CFMutableArrayRef a = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
        j->p++;
        jp_ws(j);
        if (j->p < j->end && *j->p == ']') {
            j->p++;
            return a;
        }
        for (;;) {
            CFTypeRef v = jp_value(j, depth + 1);
            if (v == NULL)
                break;
            CFArrayAppendValue(a, v);
            CFRelease(v);
            jp_ws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == ']') {
                j->p++;
                return a;
            }
            break;
        }
        CFRelease(a);
        return NULL;
    }
    if (j->end - j->p >= 4 && !strncmp(j->p, "true", 4)) {
        j->p += 4;
        return CFRetain(kCFBooleanTrue);
    }
    if (j->end - j->p >= 5 && !strncmp(j->p, "false", 5)) {
        j->p += 5;
        return CFRetain(kCFBooleanFalse);
    }
    if (*j->p == '-' || isdigit((unsigned char)*j->p)) {
        char buf[64];
        size_t n = 0;
        int isfloat = 0;
        while (j->p < j->end && n + 1 < sizeof(buf) && strchr("+-0123456789.eE", *j->p) != NULL) {
            if (*j->p == '.' || *j->p == 'e' || *j->p == 'E')
                isfloat = 1;
            buf[n++] = *j->p++;
        }
        buf[n] = 0;
        if (isfloat) {
            double d = strtod(buf, NULL);
            return CFNumberCreate(NULL, kCFNumberDoubleType, &d);
        } else {
            long long l = strtoll(buf, NULL, 10);
            return CFNumberCreate(NULL, kCFNumberLongLongType, &l);
        }
    }
    // null has no property list form
    return NULL;
}

static CFPropertyListRef parse_json(CFDataRef data)
{
    struct jp j = { (const char *)CFDataGetBytePtr(data), (const char *)CFDataGetBytePtr(data) + CFDataGetLength(data) };
    CFTypeRef v = jp_value(&j, 0);

    jp_ws(&j);
    if (v != NULL && j.p != j.end) {
        CFRelease(v);
        return NULL;
    }
    return v;
}

CFPropertyListRef pl_parse(CFDataRef data, CFPropertyListFormat *fmt, char **err)
{
    CFErrorRef e = NULL;
    CFPropertyListFormat f = kCFPropertyListXMLFormat_v1_0;
    CFPropertyListRef pl;

    pl = CFPropertyListCreateWithData(NULL, data, kCFPropertyListMutableContainersAndLeaves, &f, &e);
    if (pl == NULL && (pl = parse_json(data)) != NULL) {
        if (e != NULL)
            CFRelease(e);
        if (fmt != NULL)
            *fmt = kCFPropertyListXMLFormat_v1_0;
        return pl;
    }
    if (pl == NULL) {
        if (err != NULL) {
            CFStringRef d = e != NULL ? CFErrorCopyDescription(e) : NULL;
            *err = d != NULL ? pl_cstr(d) : strdup("not a property list");
            if (d != NULL)
                CFRelease(d);
        }
        if (e != NULL)
            CFRelease(e);
        return NULL;
    }
    if (fmt != NULL)
        *fmt = f;
    return pl;
}

CFPropertyListRef pl_load(const char *path, CFPropertyListFormat *fmt, char **err)
{
    CFDataRef data = pl_read_file(path);
    CFPropertyListRef pl;

    if (data == NULL) {
        if (err != NULL)
            *err = strdup("file does not exist or is not readable");
        return NULL;
    }
    pl = pl_parse(data, fmt, err);
    CFRelease(data);
    return pl;
}

CFDataRef pl_serialize(CFPropertyListRef pl, CFPropertyListFormat fmt)
{
    return CFPropertyListCreateData(NULL, pl, fmt, 0, NULL);
}

int pl_save(const char *path, CFPropertyListRef pl, CFPropertyListFormat fmt)
{
    CFDataRef data = pl_serialize(pl, fmt);
    int r;

    if (data == NULL)
        return -1;
    r = pl_write_file(path, data);
    CFRelease(data);
    return r;
}

static void spaces(FILE *f, int n)
{
    while (n-- > 0)
        fputc(' ', f);
}

static void format_date(char *buf, size_t len, CFDateRef d)
{
    time_t t = (time_t)(CFDateGetAbsoluteTime(d) + kCFAbsoluteTimeIntervalSince1970);
    struct tm tm;

    gmtime_r(&t, &tm);
    strftime(buf, len, "%Y-%m-%d %H:%M:%S +0000", &tm);
}

static void print_data(FILE *f, CFDataRef d)
{
    CFIndex i, len = CFDataGetLength(d);
    const UInt8 *p = CFDataGetBytePtr(d);

    fprintf(f, "{length = %ld, bytes = 0x", (long)len);
    for (i = 0; i < len; i++)
        fprintf(f, "%02x", p[i]);
    fputc('}', f);
}

static void print_number(FILE *f, CFNumberRef n)
{
    if (CFNumberIsFloatType(n)) {
        double v;
        CFNumberGetValue(n, kCFNumberDoubleType, &v);
        fprintf(f, "%.15g", v);
    } else {
        long long v;
        CFNumberGetValue(n, kCFNumberLongLongType, &v);
        fprintf(f, "%lld", v);
    }
}

static int bare_word(const char *s)
{
    if (*s == 0)
        return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && *s != '.')
            return 0;
    return 1;
}

static void print_quoted(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        switch (*s) {
        case '"': fputs("\\\"", f); break;
        case '\\': fputs("\\\\", f); break;
        case '\n': fputs("\\n", f); break;
        case '\t': fputs("\\t", f); break;
        default: fputc(*s, f);
        }
    }
    fputc('"', f);
}

static void print_openstep_string(FILE *f, CFStringRef s)
{
    char *c = pl_cstr(s);

    if (bare_word(c))
        fputs(c, f);
    else
        print_quoted(f, c);
    free(c);
}

static CFArrayRef sorted_keys(CFDictionaryRef d)
{
    CFIndex n = CFDictionaryGetCount(d);
    const void **keys = malloc(sizeof(void *) * (size_t)(n > 0 ? n : 1));
    CFMutableArrayRef a;

    CFDictionaryGetKeysAndValues(d, keys, NULL);
    a = CFArrayCreateMutable(NULL, n, &kCFTypeArrayCallBacks);
    for (CFIndex i = 0; i < n; i++)
        CFArrayAppendValue(a, keys[i]);
    free(keys);
    CFArraySortValues(a, CFRangeMake(0, n), (CFComparatorFunction)CFStringCompare, NULL);
    return a;
}

void pl_print_openstep(FILE *f, CFTypeRef v, int indent)
{
    CFTypeID t = CFGetTypeID(v);
    char buf[64];

    if (t == CFStringGetTypeID()) {
        print_openstep_string(f, v);
    } else if (t == CFBooleanGetTypeID()) {
        fputs(CFBooleanGetValue(v) ? "1" : "0", f);
    } else if (t == CFNumberGetTypeID()) {
        print_number(f, v);
    } else if (t == CFDateGetTypeID()) {
        format_date(buf, sizeof(buf), v);
        fprintf(f, "\"%s\"", buf);
    } else if (t == CFDataGetTypeID()) {
        print_data(f, v);
    } else if (t == CFArrayGetTypeID()) {
        CFIndex n = CFArrayGetCount(v);
        fputs("(\n", f);
        for (CFIndex i = 0; i < n; i++) {
            spaces(f, indent + 4);
            pl_print_openstep(f, CFArrayGetValueAtIndex(v, i), indent + 4);
            fputs(i + 1 < n ? ",\n" : "\n", f);
        }
        spaces(f, indent);
        fputc(')', f);
    } else if (t == CFDictionaryGetTypeID()) {
        CFArrayRef keys = sorted_keys(v);
        fputs("{\n", f);
        for (CFIndex i = 0; i < CFArrayGetCount(keys); i++) {
            CFTypeRef k = CFArrayGetValueAtIndex(keys, i);
            spaces(f, indent + 4);
            print_openstep_string(f, k);
            fputs(" = ", f);
            pl_print_openstep(f, CFDictionaryGetValue(v, k), indent + 4);
            fputs(";\n", f);
        }
        CFRelease(keys);
        spaces(f, indent);
        fputc('}', f);
    }
}

void pl_print_human(FILE *f, CFTypeRef v, int indent)
{
    CFTypeID t = CFGetTypeID(v);
    char buf[64];
    char *c;

    if (t == CFStringGetTypeID()) {
        c = pl_cstr(v);
        print_quoted(f, c);
        free(c);
    } else if (t == CFBooleanGetTypeID()) {
        fputs(CFBooleanGetValue(v) ? "true" : "false", f);
    } else if (t == CFNumberGetTypeID()) {
        print_number(f, v);
    } else if (t == CFDateGetTypeID()) {
        format_date(buf, sizeof(buf), v);
        fputs(buf, f);
    } else if (t == CFDataGetTypeID()) {
        print_data(f, v);
    } else if (t == CFArrayGetTypeID()) {
        fputs("[\n", f);
        for (CFIndex i = 0; i < CFArrayGetCount(v); i++) {
            spaces(f, indent + 2);
            fprintf(f, "%ld => ", (long)i);
            pl_print_human(f, CFArrayGetValueAtIndex(v, i), indent + 2);
            fputc('\n', f);
        }
        spaces(f, indent);
        fputc(']', f);
    } else if (t == CFDictionaryGetTypeID()) {
        CFArrayRef keys = sorted_keys(v);
        fputs("{\n", f);
        for (CFIndex i = 0; i < CFArrayGetCount(keys); i++) {
            CFTypeRef k = CFArrayGetValueAtIndex(keys, i);
            spaces(f, indent + 2);
            c = pl_cstr(k);
            print_quoted(f, c);
            free(c);
            fputs(" => ", f);
            pl_print_human(f, CFDictionaryGetValue(v, k), indent + 2);
            fputc('\n', f);
        }
        CFRelease(keys);
        spaces(f, indent);
        fputc('}', f);
    }
}

static void json_string(FILE *f, CFStringRef s)
{
    char *c = pl_cstr(s);

    fputc('"', f);
    for (unsigned char *p = (unsigned char *)c; *p; p++) {
        switch (*p) {
        case '"': fputs("\\\"", f); break;
        case '\\': fputs("\\\\", f); break;
        case '/': fputs("\\/", f); break;
        case '\n': fputs("\\n", f); break;
        case '\r': fputs("\\r", f); break;
        case '\t': fputs("\\t", f); break;
        case '\b': fputs("\\b", f); break;
        case '\f': fputs("\\f", f); break;
        default:
            if (*p < 0x20)
                fprintf(f, "\\u%04x", *p);
            else
                fputc(*p, f);
        }
    }
    fputc('"', f);
    free(c);
}

int pl_print_json(FILE *f, CFTypeRef v, int indent, int pretty)
{
    CFTypeID t = CFGetTypeID(v);

    if (t == CFStringGetTypeID()) {
        json_string(f, v);
    } else if (t == CFBooleanGetTypeID()) {
        fputs(CFBooleanGetValue(v) ? "true" : "false", f);
    } else if (t == CFNumberGetTypeID()) {
        print_number(f, v);
    } else if (t == CFArrayGetTypeID()) {
        CFIndex n = CFArrayGetCount(v);
        fputc('[', f);
        for (CFIndex i = 0; i < n; i++) {
            if (pretty) {
                fputc('\n', f);
                spaces(f, indent + 2);
            }
            if (!pl_print_json(f, CFArrayGetValueAtIndex(v, i), indent + 2, pretty))
                return 0;
            if (i + 1 < n)
                fputc(',', f);
        }
        if (pretty && n > 0) {
            fputc('\n', f);
            spaces(f, indent);
        }
        fputc(']', f);
    } else if (t == CFDictionaryGetTypeID()) {
        CFArrayRef keys = sorted_keys(v);
        CFIndex n = CFArrayGetCount(keys);
        fputc('{', f);
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef k = CFArrayGetValueAtIndex(keys, i);
            if (pretty) {
                fputc('\n', f);
                spaces(f, indent + 2);
            }
            json_string(f, k);
            fputs(pretty ? " : " : ":", f);
            if (!pl_print_json(f, CFDictionaryGetValue(v, k), indent + 2, pretty)) {
                CFRelease(keys);
                return 0;
            }
            if (i + 1 < n)
                fputc(',', f);
        }
        CFRelease(keys);
        if (pretty && n > 0) {
            fputc('\n', f);
            spaces(f, indent);
        }
        fputc('}', f);
    } else {
        return 0;
    }
    return 1;
}

const char *pl_type_name(CFTypeRef v)
{
    CFTypeID t = CFGetTypeID(v);

    if (t == CFStringGetTypeID())
        return "string";
    if (t == CFBooleanGetTypeID())
        return "bool";
    if (t == CFNumberGetTypeID())
        return CFNumberIsFloatType(v) ? "float" : "integer";
    if (t == CFDateGetTypeID())
        return "date";
    if (t == CFDataGetTypeID())
        return "data";
    if (t == CFArrayGetTypeID())
        return "array";
    if (t == CFDictionaryGetTypeID())
        return "dictionary";
    return "unknown";
}

int pl_parse_bool(const char *s)
{
    if (!strcasecmp(s, "yes") || !strcasecmp(s, "true") || !strcmp(s, "1"))
        return 1;
    if (!strcasecmp(s, "no") || !strcasecmp(s, "false") || !strcmp(s, "0"))
        return 0;
    return -1;
}

static time_t utc_mktime(struct tm *tm)
{
    // days from the civil date, so the local time zone never enters
    int y = tm->tm_year + 1900, m = tm->tm_mon + 1, d = tm->tm_mday;
    long era, yoe, doy, doe, days;

    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + doe - 719468;
    return (time_t)(days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec);
}

CFDateRef pl_parse_date(const char *s)
{
    struct tm tm;
    const char *formats[] = { "%Y-%m-%dT%H:%M:%SZ", "%Y-%m-%d %H:%M:%S +0000", "%Y-%m-%d %H:%M:%S", "%Y-%m-%d" };

    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        const char *end;
        memset(&tm, 0, sizeof(tm));
        end = strptime(s, formats[i], &tm);
        if (end != NULL && *end == 0)
            return CFDateCreate(NULL, (CFAbsoluteTime)utc_mktime(&tm) - kCFAbsoluteTimeIntervalSince1970);
    }
    return NULL;
}

CFDataRef pl_parse_hex(const char *s)
{
    CFMutableDataRef d = CFDataCreateMutable(NULL, 0);
    int hi = -1;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    for (; *s; s++) {
        int v;
        if (isspace((unsigned char)*s) || *s == '<' || *s == '>')
            continue;
        if (!isxdigit((unsigned char)*s)) {
            CFRelease(d);
            return NULL;
        }
        v = isdigit((unsigned char)*s) ? *s - '0' : (tolower((unsigned char)*s) - 'a' + 10);
        if (hi < 0) {
            hi = v;
        } else {
            UInt8 b = (UInt8)(hi << 4 | v);
            CFDataAppendBytes(d, &b, 1);
            hi = -1;
        }
    }
    if (hi >= 0) {
        CFRelease(d);
        return NULL;
    }
    return d;
}
