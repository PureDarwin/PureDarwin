// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// defaults: read and write the user's preferences, written from the public defaults(1) man page.
// Everything goes through CFPreferences (current user, any host or the current host), so other programs
// read the same values. A domain given as a path is read and written as that property list file directly.
//
// PureDarwin's CFPreferences has no daemon: each process keeps a domain in memory once read and reads the
// file again only after it calls CFPreferencesAppSynchronize (NSUserDefaults -synchronize does too).
// After a change defaults posts the notify(3) name "<domain>.prefs", the name PureDarwin's own apps
// (the Dock) watch to synchronize, so they pick a change up without being restarted.

#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

uint32_t notify_post(const char *name);

struct domain {
    char *name;          /* as given, for messages */
    CFStringRef app;     /* the CFPreferences application ID, NULL for a file */
    char *path;          /* the property list file for a path domain */
    CFStringRef host;    /* kCFPreferencesAnyHost or kCFPreferencesCurrentHost */
};

static CFStringRef host = NULL;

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

static CFDataRef read_path(const char *path)
{
    int fd = strcmp(path, "-") == 0 ? 0 : open(path, O_RDONLY);
    CFMutableDataRef d;
    unsigned char buf[65536];
    ssize_t n;

    if (fd < 0)
        return NULL;
    d = CFDataCreateMutable(kCFAllocatorDefault, 0);
    while ((n = read(fd, buf, sizeof(buf))) > 0)
        CFDataAppendBytes(d, buf, n);
    if (fd != 0)
        close(fd);
    if (n < 0) {
        CFRelease(d);
        return NULL;
    }
    return d;
}

static int write_path(const char *path, CFDataRef d)
{
    int fd = strcmp(path, "-") == 0 ? 1 : open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    const UInt8 *p = CFDataGetBytePtr(d);
    size_t len = (size_t)CFDataGetLength(d), off = 0;
    if (fd < 0)
        return -1;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (fd != 1)
                close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    return fd != 1 ? close(fd) : 0;
}

static CFPropertyListRef parse_plist(CFDataRef d)
{
    if (d == NULL || CFDataGetLength(d) == 0)
        return NULL;
    return CFPropertyListCreateWithData(kCFAllocatorDefault, d, kCFPropertyListMutableContainers, NULL, NULL);
}

/* ---- printing, in the old-style text form defaults uses ---- */

static int needs_quotes(const char *s)
{
    if (*s == 0)
        return 1;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '_' || *p == '$' || *p == '.' || *p == '/' || *p == ':' || *p >= 0x80))
            return 1;
    }
    return 0;
}

static void put_string(struct buf *b, const char *s)
{
    if (!needs_quotes(s)) {
        bputs(b, s);
        return;
    }
    bputs(b, "\"");
    for (const char *p = s; *p; p++) {
        switch (*p) {
        case '"': bputs(b, "\\\""); break;
        case '\\': bputs(b, "\\\\"); break;
        case '\n': bputs(b, "\\n"); break;
        case '\t': bputs(b, "\\t"); break;
        default: bput(b, p, 1);
        }
    }
    bputs(b, "\"");
}

static void indent(struct buf *b, int n)
{
    for (int i = 0; i < n; i++)
        bputs(b, "    ");
}

static void format_double(char *out, size_t len, double d)
{
    snprintf(out, len, "%.15g", d);
    if (strtod(out, NULL) != d)
        snprintf(out, len, "%.17g", d);
}

static void date_text(CFDateRef date, char *out, size_t len)
{
    time_t t = (time_t)floor(CFDateGetAbsoluteTime(date) + kCFAbsoluteTimeIntervalSince1970);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, len, "%Y-%m-%d %H:%M:%S +0000", &tm);
}

static void print_value(struct buf *b, CFTypeRef v, int depth)
{
    if (is_type(v, CFDictionaryGetTypeID())) {
        CFArrayRef keys = sorted_keys(v);
        bputs(b, "{\n");
        for (CFIndex i = 0; i < CFArrayGetCount(keys); i++) {
            CFTypeRef k = CFArrayGetValueAtIndex(keys, i);
            CFTypeRef val = CFDictionaryGetValue(v, k);
            char *ks = is_type(k, CFStringGetTypeID()) ? cfstr_dup(k) : strdup("?");
            indent(b, depth + 1);
            put_string(b, ks);
            free(ks);
            bputs(b, " = ");
            /* nested containers line up four spaces after the '=' as on macOS */
            if (is_type(val, CFDictionaryGetTypeID()) || is_type(val, CFArrayGetTypeID()))
                indent(b, depth + 1);
            print_value(b, val, depth + 1);
            bputs(b, ";\n");
        }
        indent(b, depth);
        bputs(b, "}");
        CFRelease(keys);
    } else if (is_type(v, CFArrayGetTypeID())) {
        CFIndex n = CFArrayGetCount(v);
        bputs(b, "(\n");
        for (CFIndex i = 0; i < n; i++) {
            indent(b, depth + 1);
            print_value(b, CFArrayGetValueAtIndex(v, i), depth + 1);
            bputs(b, i + 1 < n ? ",\n" : "\n");
        }
        indent(b, depth);
        bputs(b, ")");
    } else if (is_type(v, CFStringGetTypeID())) {
        char *s = cfstr_dup(v);
        put_string(b, s);
        free(s);
    } else if (is_type(v, CFBooleanGetTypeID())) {
        bputs(b, CFBooleanGetValue(v) ? "1" : "0");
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
        date_text(v, tmp, sizeof(tmp));
        bprintf(b, "\"%s\"", tmp);
    } else if (is_type(v, CFDataGetTypeID())) {
        CFIndex n = CFDataGetLength(v);
        const UInt8 *p = CFDataGetBytePtr(v);
        bprintf(b, "{length = %ld, bytes = 0x", (long)n);
        for (CFIndex i = 0; i < n; i++) {
            if (n > 24 && i == 16) {
                bputs(b, " ... ");
                i = n - 8;
            }
            bprintf(b, "%02x", p[i]);
        }
        bputs(b, "}");
    } else {
        bputs(b, "<unknown>");
    }
}

static void print_top(CFTypeRef v)
{
    struct buf b = { 0 };
    if (is_type(v, CFStringGetTypeID())) {
        char *s = cfstr_dup(v);
        bputs(&b, s);
        free(s);
    } else if (is_type(v, CFDateGetTypeID())) {
        char tmp[64];
        date_text(v, tmp, sizeof(tmp));
        bputs(&b, tmp);
    } else {
        print_value(&b, v, 0);
    }
    bputs(&b, "\n");
    fwrite(b.p, 1, b.len, stdout);
    free(b.p);
}

static const char *type_word(CFTypeRef v)
{
    if (is_type(v, CFDictionaryGetTypeID())) return "dictionary";
    if (is_type(v, CFArrayGetTypeID())) return "array";
    if (is_type(v, CFStringGetTypeID())) return "string";
    if (is_type(v, CFBooleanGetTypeID())) return "boolean";
    if (is_type(v, CFNumberGetTypeID())) return CFNumberIsFloatType(v) ? "float" : "integer";
    if (is_type(v, CFDateGetTypeID())) return "date";
    if (is_type(v, CFDataGetTypeID())) return "data";
    return "unknown";
}

/* ---- domains ---- */

static const char *home(void)
{
    const char *h = getenv("HOME");
    return h && *h ? h : "/var/root";
}

static int is_path_domain(const char *name)
{
    return name[0] == '/' || name[0] == '~' || strstr(name, "/") != NULL;
}

static struct domain *open_domain(const char *name)
{
    struct domain *d = calloc(1, sizeof(*d));
    d->name = strdup(name);
    d->host = host;
    if (!strcmp(name, "-g") || !strcmp(name, "-globalDomain") || !strcmp(name, "NSGlobalDomain") || !strcmp(name, "Apple Global Domain")) {
        d->app = kCFPreferencesAnyApplication;
        free(d->name);
        d->name = strdup("NSGlobalDomain");
    } else if (is_path_domain(name)) {
        char *p;
        size_t l;
        if (name[0] == '~') {
            p = malloc(strlen(home()) + strlen(name) + 8);
            sprintf(p, "%s%s", home(), name + 1);
        } else {
            p = malloc(strlen(name) + 8);
            strcpy(p, name);
        }
        l = strlen(p);
        /* "defaults read /path/to/thing" means /path/to/thing.plist, as on macOS */
        if (l < 6 || strcmp(p + l - 6, ".plist") != 0)
            strcat(p, ".plist");
        d->path = p;
    } else {
        d->app = cfstr(name);
    }
    return d;
}

static CFMutableDictionaryRef domain_copy(struct domain *d)
{
    CFMutableDictionaryRef out = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (d->path != NULL) {
        CFDataRef data = read_path(d->path);
        CFPropertyListRef pl = parse_plist(data);
        if (data)
            CFRelease(data);
        if (is_type(pl, CFDictionaryGetTypeID())) {
            CFRelease(out);
            out = (CFMutableDictionaryRef)pl;
        } else if (pl) {
            CFRelease(pl);
        }
        return out;
    }
    {
        CFArrayRef keys = CFPreferencesCopyKeyList(d->app, kCFPreferencesCurrentUser, d->host);
        if (keys != NULL) {
            for (CFIndex i = 0; i < CFArrayGetCount(keys); i++) {
                CFStringRef k = CFArrayGetValueAtIndex(keys, i);
                CFPropertyListRef v = CFPreferencesCopyValue(k, d->app, kCFPreferencesCurrentUser, d->host);
                if (v != NULL) {
                    CFDictionarySetValue(out, k, v);
                    CFRelease(v);
                }
            }
            CFRelease(keys);
        }
    }
    return out;
}

static int domain_exists(struct domain *d)
{
    if (d->path != NULL)
        return access(d->path, F_OK) == 0;
    {
        CFDictionaryRef c = domain_copy(d);
        int n = (int)CFDictionaryGetCount(c);
        CFRelease(c);
        return n > 0;
    }
}

static CFPropertyListRef domain_value(struct domain *d, CFStringRef key)
{
    if (d->path != NULL) {
        CFMutableDictionaryRef c = domain_copy(d);
        CFTypeRef v = CFDictionaryGetValue(c, key);
        if (v)
            CFRetain(v);
        CFRelease(c);
        return v;
    }
    return CFPreferencesCopyValue(key, d->app, kCFPreferencesCurrentUser, d->host);
}

static void post_change(struct domain *d)
{
    char *n, *note;
    if (d->app == NULL)
        return;
    n = d->app == kCFPreferencesAnyApplication ? strdup("NSGlobalDomain") : cfstr_dup(d->app);
    note = malloc(strlen(n) + 8);
    sprintf(note, "%s.prefs", n);
    notify_post(note);
    free(note);
    free(n);
}

/* writes the whole dictionary of a path domain */
static int file_save(struct domain *d, CFDictionaryRef dict)
{
    CFDataRef data = CFPropertyListCreateData(kCFAllocatorDefault, dict, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
    int r;
    if (data == NULL) {
        fprintf(stderr, "Could not write domain %s: the value is not a property list\n", d->name);
        return 1;
    }
    r = write_path(d->path, data);
    CFRelease(data);
    if (r < 0) {
        fprintf(stderr, "Could not write domain %s: %s\n", d->path, strerror(errno));
        return 1;
    }
    return 0;
}

static int domain_sync(struct domain *d)
{
    if (!CFPreferencesSynchronize(d->app, kCFPreferencesCurrentUser, d->host)) {
        fprintf(stderr, "Could not write domain %s, the preferences file could not be saved\n", d->name);
        return 1;
    }
    post_change(d);
    return 0;
}

/* sets (or with value NULL removes) keys, then saves */
static int domain_set(struct domain *d, CFStringRef key, CFPropertyListRef value)
{
    if (d->path != NULL) {
        CFMutableDictionaryRef c = domain_copy(d);
        int r;
        if (value)
            CFDictionarySetValue(c, key, value);
        else
            CFDictionaryRemoveValue(c, key);
        r = file_save(d, c);
        CFRelease(c);
        return r;
    }
    CFPreferencesSetValue(key, value, d->app, kCFPreferencesCurrentUser, d->host);
    return domain_sync(d);
}

static int domain_replace(struct domain *d, CFDictionaryRef dict)
{
    if (d->path != NULL)
        return file_save(d, dict);
    {
        CFArrayRef keys = CFPreferencesCopyKeyList(d->app, kCFPreferencesCurrentUser, d->host);
        if (keys != NULL) {
            CFPreferencesSetMultiple(NULL, keys, d->app, kCFPreferencesCurrentUser, d->host);
            CFRelease(keys);
        }
        if (dict != NULL && CFDictionaryGetCount(dict) > 0)
            CFPreferencesSetMultiple(dict, NULL, d->app, kCFPreferencesCurrentUser, d->host);
    }
    return domain_sync(d);
}

/* the domain names in ~/Library/Preferences, or its ByHost folder for -currentHost */
static CFArrayRef domain_names(void)
{
    CFMutableArrayRef out = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    char dir[4096];
    DIR *dp;
    struct dirent *e;
    int byhost = host == kCFPreferencesCurrentHost;

    snprintf(dir, sizeof(dir), "%s/Library/Preferences%s", home(), byhost ? "/ByHost" : "");
    if ((dp = opendir(dir)) != NULL) {
        while ((e = readdir(dp)) != NULL) {
            size_t l = strlen(e->d_name);
            char name[1024];
            CFStringRef s;
            if (e->d_name[0] == '.' || l <= 6 || l >= sizeof(name) || strcmp(e->d_name + l - 6, ".plist") != 0)
                continue;
            memcpy(name, e->d_name, l - 6);
            name[l - 6] = 0;
            if (byhost) {
                /* <domain>.<host id>.plist */
                char *dot = strrchr(name, '.');
                if (dot == NULL)
                    continue;
                *dot = 0;
            }
            s = cfstr(name);
            if (s && !CFArrayContainsValue(out, CFRangeMake(0, CFArrayGetCount(out)), s))
                CFArrayAppendValue(out, s);
            if (s)
                CFRelease(s);
        }
        closedir(dp);
    }
    CFArraySortValues(out, CFRangeMake(0, CFArrayGetCount(out)), (CFComparatorFunction)CFStringCompare, NULL);
    return out;
}

/* ---- values from the command line ---- */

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

static CFDataRef parse_hex(const char *s)
{
    CFMutableDataRef d = CFDataCreateMutable(kCFAllocatorDefault, 0);
    int half = -1;
    if (s[0] == '<')
        s++;
    for (; *s && *s != '>'; s++) {
        int v;
        if (*s == ' ')
            continue;
        if (*s >= '0' && *s <= '9')
            v = *s - '0';
        else if (*s >= 'a' && *s <= 'f')
            v = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F')
            v = *s - 'A' + 10;
        else {
            CFRelease(d);
            return NULL;
        }
        if (half < 0) {
            half = v;
        } else {
            UInt8 c = (UInt8)(half << 4 | v);
            CFDataAppendBytes(d, &c, 1);
            half = -1;
        }
    }
    if (half >= 0) {
        CFRelease(d);
        return NULL;
    }
    return d;
}

/* a value with no type flag is read as an old-style property list, and is a string when it is not one */
static CFPropertyListRef untyped(const char *s)
{
    CFDataRef d = CFDataCreate(kCFAllocatorDefault, (const UInt8 *)s, (CFIndex)strlen(s));
    CFPropertyListRef v = NULL;
    if (*s == '{' || *s == '(' || *s == '<' || *s == '"')
        v = CFPropertyListCreateWithData(kCFAllocatorDefault, d, kCFPropertyListMutableContainers, NULL, NULL);
    CFRelease(d);
    return v ? v : cfstr(s);
}

static int is_type_flag(const char *a)
{
    static const char *flags[] = { "-string", "-data", "-int", "-integer", "-float", "-bool", "-boolean", "-date", NULL };
    for (int i = 0; flags[i]; i++)
        if (!strcmp(a, flags[i]))
            return 1;
    return 0;
}

/* one value, with or without a type flag in front, consuming its arguments */
static CFPropertyListRef take_value(int argc, char **argv, int *i)
{
    const char *a = argv[*i];
    const char *v;
    char *e;

    if (!is_type_flag(a)) {
        (*i)++;
        return untyped(a);
    }
    if (*i + 1 >= argc) {
        fprintf(stderr, "Missing value after %s\n", a);
        return NULL;
    }
    v = argv[*i + 1];
    *i += 2;
    if (!strcmp(a, "-string"))
        return cfstr(v);
    if (!strcmp(a, "-int") || !strcmp(a, "-integer")) {
        long long l;
        errno = 0;
        l = strtoll(v, &e, 0);
        if (*v == 0 || *e != 0 || errno) {
            fprintf(stderr, "Value %s is not an integer\n", v);
            return NULL;
        }
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberLongLongType, &l);
    }
    if (!strcmp(a, "-float")) {
        double d = strtod(v, &e);
        if (*v == 0 || *e != 0) {
            fprintf(stderr, "Value %s is not a float\n", v);
            return NULL;
        }
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &d);
    }
    if (!strcmp(a, "-bool") || !strcmp(a, "-boolean")) {
        if (!strcasecmp(v, "yes") || !strcasecmp(v, "true") || !strcmp(v, "1"))
            return CFRetain(kCFBooleanTrue);
        if (!strcasecmp(v, "no") || !strcasecmp(v, "false") || !strcmp(v, "0"))
            return CFRetain(kCFBooleanFalse);
        fprintf(stderr, "Value %s is not a boolean (YES, NO, TRUE, FALSE)\n", v);
        return NULL;
    }
    if (!strcmp(a, "-date")) {
        CFDateRef d = parse_date(v);
        if (d == NULL)
            fprintf(stderr, "Value %s is not a date, use YYYY-MM-DD HH:MM:SS +0000\n", v);
        return d;
    }
    if (!strcmp(a, "-data")) {
        CFDataRef d = parse_hex(v);
        if (d == NULL)
            fprintf(stderr, "Value %s is not hex data\n", v);
        return d;
    }
    return NULL;
}

/* ---- commands ---- */

static void usage(void)
{
    fprintf(stderr,
        "Command line interface to a user's defaults.\n"
        "Syntax:\n"
        "\n"
        "'defaults' [-currentHost | -host <hostname>] followed by one of the following:\n"
        "\n"
        "  read                                 shows all defaults\n"
        "  read <domain>                        shows defaults for given domain\n"
        "  read <domain> <key>                  shows defaults for given domain, key\n"
        "\n"
        "  read-type <domain> <key>             shows the type for the given domain, key\n"
        "\n"
        "  write <domain> <domain_rep>          writes domain (overwrites existing)\n"
        "  write <domain> <key> <value>         writes key for domain\n"
        "\n"
        "  rename <domain> <old_key> <new_key>  renames old_key to new_key\n"
        "\n"
        "  delete <domain>                      deletes domain\n"
        "  delete <domain> <key>                deletes key in domain\n"
        "\n"
        "  import <domain> <path to plist>      writes the plist at path to domain\n"
        "  import <domain> -                    writes a plist from stdin to domain\n"
        "  export <domain> <path to plist>      saves domain as a binary plist to path\n"
        "  export <domain> -                    writes domain as an xml plist to stdout\n"
        "  domains                              lists all domains\n"
        "  find <word>                          lists all entries containing word\n"
        "  help                                 print this help\n"
        "\n"
        "<domain> is ( <domain_name> | -app <application_name> | -globalDomain )\n"
        "         or a path to a file omitting the '.plist' extension\n"
        "\n"
        "<value> is one of:\n"
        "  <value_rep>\n"
        "  -string <string_value>\n"
        "  -data <hex_digits>\n"
        "  -int[eger] <integer_value>\n"
        "  -float  <floating-point_value>\n"
        "  -bool[ean] (true | false | yes | no)\n"
        "  -date <date_rep>\n"
        "  -array <value1> <value2> ...\n"
        "  -array-add <value1> <value2> ...\n"
        "  -dict <key1> <value1> <key2> <value2> ...\n"
        "  -dict-add <key1> <value1> ...\n");
}

static int cmd_read(int argc, char **argv)
{
    if (argc == 0) {
        CFArrayRef names = domain_names();
        CFMutableDictionaryRef all = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        struct domain *g = open_domain("-g");
        CFDictionaryRef gd = domain_copy(g);
        if (CFDictionaryGetCount(gd))
            CFDictionarySetValue(all, CFSTR("NSGlobalDomain"), gd);
        CFRelease(gd);
        for (CFIndex i = 0; i < CFArrayGetCount(names); i++) {
            char *n = cfstr_dup(CFArrayGetValueAtIndex(names, i));
            struct domain *d = open_domain(n);
            CFDictionaryRef c = domain_copy(d);
            if (CFDictionaryGetCount(c))
                CFDictionarySetValue(all, CFArrayGetValueAtIndex(names, i), c);
            CFRelease(c);
            free(n);
        }
        print_top(all);
        CFRelease(all);
        CFRelease(names);
        return 0;
    }
    {
        struct domain *d = open_domain(argv[0]);
        if (argc == 1) {
            CFDictionaryRef c;
            if (!domain_exists(d)) {
                fprintf(stderr, "Domain %s does not exist\n", d->name);
                return 1;
            }
            c = domain_copy(d);
            print_top(c);
            CFRelease(c);
            return 0;
        } else {
            CFStringRef k = cfstr(argv[1]);
            CFPropertyListRef v = domain_value(d, k);
            CFRelease(k);
            if (v == NULL) {
                fprintf(stderr, "The domain/default pair of (%s, %s) does not exist\n", d->name, argv[1]);
                return 1;
            }
            print_top(v);
            CFRelease(v);
            return 0;
        }
    }
}

static int cmd_read_type(int argc, char **argv)
{
    struct domain *d;
    CFStringRef k;
    CFPropertyListRef v;
    if (argc < 2) {
        usage();
        return 1;
    }
    d = open_domain(argv[0]);
    k = cfstr(argv[1]);
    v = domain_value(d, k);
    CFRelease(k);
    if (v == NULL) {
        fprintf(stderr, "The domain/default pair of (%s, %s) does not exist\n", d->name, argv[1]);
        return 1;
    }
    printf("Type is %s\n", type_word(v));
    CFRelease(v);
    return 0;
}

static int cmd_write(int argc, char **argv)
{
    struct domain *d;
    CFStringRef key;
    CFPropertyListRef value = NULL;
    int i, r;

    if (argc < 2) {
        usage();
        return 1;
    }
    d = open_domain(argv[0]);
    if (argc == 2) {
        /* write <domain> <domain_rep> replaces the whole domain */
        CFPropertyListRef rep = untyped(argv[1]);
        if (!is_type(rep, CFDictionaryGetTypeID())) {
            fprintf(stderr, "Rep argument is not a dictionary\nDefaults have not been changed.\n");
            if (rep)
                CFRelease(rep);
            return 1;
        }
        r = domain_replace(d, rep);
        CFRelease(rep);
        return r;
    }
    key = cfstr(argv[1]);
    i = 2;
    if (!strcmp(argv[i], "-array") || !strcmp(argv[i], "-array-add")) {
        CFMutableArrayRef a = NULL;
        if (!strcmp(argv[i], "-array-add")) {
            CFPropertyListRef old = domain_value(d, key);
            if (is_type(old, CFArrayGetTypeID()))
                a = CFArrayCreateMutableCopy(kCFAllocatorDefault, 0, old);
            if (old)
                CFRelease(old);
        }
        if (a == NULL)
            a = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
        for (i++; i < argc;) {
            CFPropertyListRef v = take_value(argc, argv, &i);
            if (v == NULL) {
                CFRelease(a);
                return 1;
            }
            CFArrayAppendValue(a, v);
            CFRelease(v);
        }
        value = a;
    } else if (!strcmp(argv[i], "-dict") || !strcmp(argv[i], "-dict-add")) {
        CFMutableDictionaryRef m = NULL;
        if (!strcmp(argv[i], "-dict-add")) {
            CFPropertyListRef old = domain_value(d, key);
            if (is_type(old, CFDictionaryGetTypeID()))
                m = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, old);
            if (old)
                CFRelease(old);
        }
        if (m == NULL)
            m = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        for (i++; i < argc;) {
            CFStringRef k;
            CFPropertyListRef v;
            if (i + 1 >= argc) {
                fprintf(stderr, "Key %s lacks a corresponding value\n", argv[i]);
                CFRelease(m);
                return 1;
            }
            /* "-dict key -string value" names the key's type too, a key is always a string */
            if (!strcmp(argv[i], "-string"))
                i++;
            k = cfstr(argv[i++]);
            if ((v = take_value(argc, argv, &i)) == NULL) {
                CFRelease(k);
                CFRelease(m);
                return 1;
            }
            CFDictionarySetValue(m, k, v);
            CFRelease(k);
            CFRelease(v);
        }
        value = m;
    } else {
        value = take_value(argc, argv, &i);
        if (value == NULL)
            return 1;
        if (i < argc) {
            fprintf(stderr, "Unexpected argument %s, leaving defaults unchanged.\n", argv[i]);
            CFRelease(value);
            return 1;
        }
    }
    r = domain_set(d, key, value);
    CFRelease(value);
    CFRelease(key);
    return r;
}

static int cmd_delete(int argc, char **argv)
{
    struct domain *d;
    if (argc < 1) {
        usage();
        return 1;
    }
    d = open_domain(argv[0]);
    if (argc == 1) {
        if (!domain_exists(d)) {
            fprintf(stderr, "Domain (%s) not found.\nDefaults have not been changed.\n", d->name);
            return 1;
        }
        if (d->path != NULL) {
            if (unlink(d->path) < 0) {
                fprintf(stderr, "Could not delete %s: %s\n", d->path, strerror(errno));
                return 1;
            }
            return 0;
        }
        return domain_replace(d, NULL);
    } else {
        CFStringRef k = cfstr(argv[1]);
        CFPropertyListRef v = domain_value(d, k);
        int r;
        if (v == NULL) {
            fprintf(stderr, "Domain (%s) not found.\nDefaults have not been changed.\n", d->name);
            CFRelease(k);
            return 1;
        }
        CFRelease(v);
        r = domain_set(d, k, NULL);
        CFRelease(k);
        return r;
    }
}

static int cmd_rename(int argc, char **argv)
{
    struct domain *d;
    CFStringRef from, to;
    CFPropertyListRef v;
    int r;
    if (argc < 3) {
        usage();
        return 1;
    }
    d = open_domain(argv[0]);
    from = cfstr(argv[1]);
    to = cfstr(argv[2]);
    v = domain_value(d, from);
    if (v == NULL) {
        fprintf(stderr, "Key %s does not exist in domain %s, leaving defaults unchanged\n", argv[1], d->name);
        return 1;
    }
    if (d->path != NULL) {
        CFMutableDictionaryRef c = domain_copy(d);
        CFDictionaryRemoveValue(c, from);
        CFDictionarySetValue(c, to, v);
        r = file_save(d, c);
        CFRelease(c);
    } else {
        CFPreferencesSetValue(from, NULL, d->app, kCFPreferencesCurrentUser, d->host);
        CFPreferencesSetValue(to, v, d->app, kCFPreferencesCurrentUser, d->host);
        r = domain_sync(d);
    }
    CFRelease(v);
    CFRelease(from);
    CFRelease(to);
    return r;
}

static int cmd_import(int argc, char **argv)
{
    struct domain *d;
    CFDataRef data;
    CFPropertyListRef pl;
    int r;
    if (argc < 2) {
        usage();
        return 1;
    }
    d = open_domain(argv[0]);
    data = read_path(argv[1]);
    if (data == NULL) {
        fprintf(stderr, "Could not read %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    pl = parse_plist(data);
    CFRelease(data);
    if (!is_type(pl, CFDictionaryGetTypeID())) {
        fprintf(stderr, "Could not import %s: it is not a property list with a dictionary at the top\n", argv[1]);
        if (pl)
            CFRelease(pl);
        return 1;
    }
    r = domain_replace(d, pl);
    CFRelease(pl);
    return r;
}

static int cmd_export(int argc, char **argv)
{
    struct domain *d;
    CFDictionaryRef c;
    CFDataRef data;
    int stdout_xml;
    if (argc < 2) {
        usage();
        return 1;
    }
    d = open_domain(argv[0]);
    if (!domain_exists(d)) {
        fprintf(stderr, "The domain %s does not exist\n", d->name);
        return 1;
    }
    stdout_xml = !strcmp(argv[1], "-");
    c = domain_copy(d);
    data = CFPropertyListCreateData(kCFAllocatorDefault, c, stdout_xml ? kCFPropertyListXMLFormat_v1_0 : kCFPropertyListBinaryFormat_v1_0, 0, NULL);
    CFRelease(c);
    if (data == NULL || write_path(argv[1], data) < 0) {
        fprintf(stderr, "Could not export domain %s to %s\n", d->name, argv[1]);
        return 1;
    }
    CFRelease(data);
    return 0;
}

static int cmd_domains(void)
{
    CFArrayRef names = domain_names();
    CFIndex n = CFArrayGetCount(names);
    for (CFIndex i = 0; i < n; i++) {
        char *s = cfstr_dup(CFArrayGetValueAtIndex(names, i));
        printf("%s%s", s, i + 1 < n ? ", " : "");
        free(s);
    }
    printf("\n");
    CFRelease(names);
    return 0;
}

static int contains_word(CFTypeRef v, CFStringRef word)
{
    if (is_type(v, CFStringGetTypeID()))
        return CFStringFind(v, word, kCFCompareCaseInsensitive).location != kCFNotFound;
    if (is_type(v, CFArrayGetTypeID())) {
        for (CFIndex i = 0; i < CFArrayGetCount(v); i++)
            if (contains_word(CFArrayGetValueAtIndex(v, i), word))
                return 1;
        return 0;
    }
    if (is_type(v, CFDictionaryGetTypeID())) {
        CFIndex n = CFDictionaryGetCount(v);
        const void **keys = malloc(sizeof(void *) * (n ? n : 1));
        const void **vals = malloc(sizeof(void *) * (n ? n : 1));
        int found = 0;
        CFDictionaryGetKeysAndValues(v, keys, vals);
        for (CFIndex i = 0; i < n && !found; i++)
            found = contains_word(keys[i], word) || contains_word(vals[i], word);
        free(keys);
        free(vals);
        return found;
    }
    return 0;
}

static void find_in(const char *name, CFStringRef word)
{
    struct domain *d = open_domain(name);
    CFDictionaryRef c = domain_copy(d);
    CFMutableDictionaryRef hits = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef keys = sorted_keys(c);
    CFStringRef dn = cfstr(name);
    int domain_match = contains_word(dn, word);

    CFRelease(dn);
    for (CFIndex i = 0; i < CFArrayGetCount(keys); i++) {
        CFTypeRef k = CFArrayGetValueAtIndex(keys, i), v = CFDictionaryGetValue(c, k);
        if (domain_match || contains_word(k, word) || contains_word(v, word))
            CFDictionarySetValue(hits, k, v);
    }
    if (CFDictionaryGetCount(hits) > 0) {
        printf("Found %ld keys in domain '%s': ", (long)CFDictionaryGetCount(hits), d->name);
        print_top(hits);
    }
    CFRelease(keys);
    CFRelease(hits);
    CFRelease(c);
}

static int cmd_find(int argc, char **argv)
{
    CFStringRef word;
    CFArrayRef names;
    if (argc < 1) {
        usage();
        return 1;
    }
    word = cfstr(argv[0]);
    names = domain_names();
    for (CFIndex i = 0; i < CFArrayGetCount(names); i++) {
        char *n = cfstr_dup(CFArrayGetValueAtIndex(names, i));
        find_in(n, word);
        free(n);
    }
    find_in("-g", word);
    CFRelease(names);
    CFRelease(word);
    return 0;
}

int main(int argc, char **argv)
{
    int i = 1;
    const char *cmd;

    host = kCFPreferencesAnyHost;
    while (i < argc) {
        if (!strcmp(argv[i], "-currentHost")) {
            host = kCFPreferencesCurrentHost;
            i++;
        } else if (!strcmp(argv[i], "-host") && i + 1 < argc) {
            /* only this machine's own preferences can be reached */
            char name[256];
            if (gethostname(name, sizeof(name)) == 0 && strcmp(name, argv[i + 1]) != 0 && strcmp(argv[i + 1], "localhost") != 0) {
                fprintf(stderr, "defaults: -host %s: only the current host is supported\n", argv[i + 1]);
                return 1;
            }
            host = kCFPreferencesCurrentHost;
            i += 2;
        } else {
            break;
        }
    }
    if (i >= argc) {
        usage();
        return 255;
    }
    cmd = argv[i++];
    /* -app <name> is the same as the application's bundle identifier here only when given one */
    for (int k = i; k + 1 < argc; k++) {
        if (!strcmp(argv[k], "-app")) {
            fprintf(stderr, "defaults: -app is not supported, give the domain (bundle identifier) instead\n");
            return 1;
        }
    }
    argc -= i;
    argv += i;
    if (!strcmp(cmd, "read"))
        return cmd_read(argc, argv);
    if (!strcmp(cmd, "read-type"))
        return cmd_read_type(argc, argv);
    if (!strcmp(cmd, "write"))
        return cmd_write(argc, argv);
    if (!strcmp(cmd, "delete") || !strcmp(cmd, "remove"))
        return cmd_delete(argc, argv);
    if (!strcmp(cmd, "rename"))
        return cmd_rename(argc, argv);
    if (!strcmp(cmd, "import"))
        return cmd_import(argc, argv);
    if (!strcmp(cmd, "export"))
        return cmd_export(argc, argv);
    if (!strcmp(cmd, "domains"))
        return cmd_domains();
    if (!strcmp(cmd, "find"))
        return cmd_find(argc, argv);
    if (!strcmp(cmd, "help") || !strcmp(cmd, "-h") || !strcmp(cmd, "--help")) {
        usage();
        return 0;
    }
    usage();
    return 255;
}
