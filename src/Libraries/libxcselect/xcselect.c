// xcselect.c - find the active developer directory and run developer tools from it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "xcselect.h"

#include <crt_externs.h>
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define LINK_PATH "/var/db/xcode_select_link"
#define CLT_PATH "/Library/Developer/CommandLineTools"
#define XCODE_DEV "/Applications/Xcode.app/Contents/Developer"
#define DEFAULT_TOOLCHAIN "XcodeDefault"

static bool is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool is_exec(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0;
}

static bool put(char *out, size_t size, const char *s)
{
    if (!out || size == 0)
        return false;
    snprintf(out, size, "%s", s);
    return strlen(s) < size;
}

static void trim_slashes(char *s)
{
    size_t n = strlen(s);
    while (n > 1 && s[n - 1] == '/')
        s[--n] = 0;
}

static bool has_suffix(const char *s, const char *suf)
{
    size_t n = strlen(s), m = strlen(suf);
    return n >= m && strcmp(s + n - m, suf) == 0;
}

// the Developer contents of an Xcode.app or Developer path, or the tools directory itself
bool xcselect_find_developer_contents_from_path(const char *path, char *out, size_t size, bool *not_xcode)
{
    char p[PATH_MAX], t[PATH_MAX];
    snprintf(p, sizeof p, "%s", path);
    trim_slashes(p);
    bool ok = false;
    if (has_suffix(p, "/Contents/Developer")) {
        ok = true;
        snprintf(t, sizeof t, "%s", p);
    } else {
        snprintf(t, sizeof t, "%s/Contents/Developer", p);
        ok = is_dir(t);
        if (!ok && strcmp(p, CLT_PATH) == 0) {
            snprintf(t, sizeof t, "%s", p);
            snprintf(p, sizeof p, "%s/usr/bin", t);
            ok = is_dir(p);
            if (not_xcode)
                *not_xcode = true;
            put(out, size, t);
            return ok;
        }
        if (!ok)
            snprintf(t, sizeof t, "%s/Xcode.app/Contents/Developer", p);
    }
    if (not_xcode)
        *not_xcode = !ok;
    put(out, size, t);
    return ok;
}

bool xcselect_get_developer_dir_path(char *path, size_t size, bool *from_env, bool *b, bool *c)
{
    char buf[PATH_MAX], link[PATH_MAX];
    if (from_env)
        *from_env = false;
    if (b)
        *b = false;
    if (c)
        *c = false;
    const char *env = getenv("DEVELOPER_DIR");
    if (env && *env) {
        snprintf(buf, sizeof buf, "%s", env);
        trim_slashes(buf);
        if (has_suffix(buf, ".app"))
            strlcat(buf, "/Contents/Developer", sizeof buf);
        if (from_env)
            *from_env = true;
        return put(path, size, buf);
    }
    ssize_t n = readlink(LINK_PATH, link, sizeof link - 1);
    if (n > 0) {
        link[n] = 0;
        if (is_dir(link))
            return put(path, size, link);
    }
    if (is_dir(CLT_PATH "/usr/bin"))
        return put(path, size, CLT_PATH);
    if (is_dir(XCODE_DEV))
        return put(path, size, XCODE_DEV);
    return false;
}

// SDK and platform lookup

// the platform and SDK directories for a name like macosx, iphoneos17.0 or an SDK path
static bool find_sdk(const char *dev, const char *name, char *sdk, char *platform, size_t size)
{
    char base[64], ver[32] = "", p[PATH_MAX];
    if (name[0] == '/') {
        snprintf(sdk, size, "%s", name);
        trim_slashes(sdk);
        const char *cut = strstr(sdk, "/Developer/SDKs/");
        if (cut)
            snprintf(platform, size, "%.*s", (int)(cut - sdk), sdk);
        else
            platform[0] = 0;
        return is_dir(sdk);
    }
    size_t n = strlen(name);
    while (n > 0 && (isdigit((unsigned char)name[n - 1]) || name[n - 1] == '.'))
        n--;
    if (n == 0 || n >= sizeof base)
        return false;
    for (size_t i = 0; i < n; i++)
        base[i] = tolower((unsigned char)name[i]);
    base[n] = 0;
    snprintf(ver, sizeof ver, "%s", name + n);
    platform[0] = 0;
    // the Command Line Tools keep their SDKs in SDKs/ with no platform around them
    snprintf(p, sizeof p, "%s/SDKs", dev);
    DIR *d = opendir(p);
    struct dirent *e;
    bool found = false;
    while (d && !found && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l != n + strlen(ver) + 4 || strncasecmp(e->d_name, base, n) != 0
            || strncmp(e->d_name + n, ver, strlen(ver)) != 0 || !has_suffix(e->d_name, ".sdk"))
            continue;
        snprintf(sdk, size, "%s/SDKs/%s", dev, e->d_name);
        found = is_dir(sdk);
    }
    if (d)
        closedir(d);
    if (found)
        return true;
    snprintf(p, sizeof p, "%s/Platforms", dev);
    d = opendir(p);
    if (!d)
        return false;
    while (!found && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 10 || !has_suffix(e->d_name, ".platform") || l - 9 != n)
            continue;
        if (strncasecmp(e->d_name, base, n) != 0)
            continue;
        snprintf(platform, size, "%s/Platforms/%s", dev, e->d_name);
        snprintf(sdk, size, "%s/Developer/SDKs/%.*s%s.sdk", platform, (int)n, e->d_name, ver);
        found = is_dir(sdk);
    }
    closedir(d);
    return found;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    size_t cap = 1 << 16, len = 0;
    char *s = malloc(cap + 1);
    size_t r;
    while (s && (r = fread(s + len, 1, cap - len, f)) > 0) {
        len += r;
        if (len == cap) {
            cap *= 2;
            s = realloc(s, cap + 1);
        }
    }
    fclose(f);
    if (s)
        s[len] = 0;
    return s;
}

// a string value from an SDKSettings json or xml plist, NULL when the key is not there
static bool sdk_setting(const char *sdk, const char *key, char *out, size_t size)
{
    char p[PATH_MAX], pat[128];
    bool ok = false;
    snprintf(p, sizeof p, "%s/SDKSettings.json", sdk);
    char *s = slurp(p);
    if (s) {
        snprintf(pat, sizeof pat, "\"%s\"", key);
        char *k = strstr(s, pat);
        if (k) {
            k += strlen(pat);
            while (*k == ' ' || *k == ':' || *k == '\t' || *k == '\n')
                k++;
            if (*k == '"') {
                char *e = strchr(++k, '"');
                if (e) {
                    snprintf(out, size, "%.*s", (int)(e - k), k);
                    ok = true;
                }
            }
        }
        free(s);
        if (ok)
            return true;
    }
    snprintf(p, sizeof p, "%s/SDKSettings.plist", sdk);
    s = slurp(p);
    if (s) {
        snprintf(pat, sizeof pat, "<key>%s</key>", key);
        char *k = strstr(s, pat);
        if (k && (k = strstr(k, "<string>"))) {
            k += 8;
            char *e = strstr(k, "</string>");
            if (e) {
                snprintf(out, size, "%.*s", (int)(e - k), k);
                ok = true;
            }
        }
        free(s);
    }
    return ok;
}

static bool sdk_version(const char *sdk, char *out, size_t size)
{
    if (sdk_setting(sdk, "Version", out, size))
        return true;
    // MacOSX26.5.sdk
    const char *b = strrchr(sdk, '/');
    b = b ? b + 1 : sdk;
    while (*b && !isdigit((unsigned char)*b))
        b++;
    char *dot = strstr(b, ".sdk");
    if (!dot || dot == b)
        return false;
    snprintf(out, size, "%.*s", (int)(dot - b), b);
    return true;
}

// manpaths

struct manpaths {
    unsigned long n;
    char *paths[4];
};

void *xcselect_get_manpaths(const char *sdk)
{
    char dev[PATH_MAX], s[PATH_MAX], pl[PATH_MAX], t[PATH_MAX];
    if (!sdk || !xcselect_get_developer_dir_path(dev, sizeof dev, NULL, NULL, NULL))
        return NULL;
    struct manpaths *m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    pl[0] = 0;
    if (find_sdk(dev, sdk, s, pl, sizeof s)) {
        snprintf(t, sizeof t, "%s/usr/share/man", s);
        m->paths[m->n++] = strdup(t);
    }
    if (pl[0]) {
        snprintf(t, sizeof t, "%s/usr/share/man", pl);
        m->paths[m->n++] = strdup(t);
    }
    snprintf(t, sizeof t, "%s/usr/share/man", dev);
    m->paths[m->n++] = strdup(t);
    snprintf(t, sizeof t, "%s/Toolchains/" DEFAULT_TOOLCHAIN ".xctoolchain/usr/share/man", dev);
    m->paths[m->n++] = strdup(t);
    return m;
}

unsigned long xcselect_manpaths_get_num_paths(void *manpaths)
{
    return manpaths ? ((struct manpaths *)manpaths)->n : 0;
}

const char *xcselect_manpaths_get_path(void *manpaths, unsigned long index)
{
    struct manpaths *m = manpaths;
    return m && index < m->n ? m->paths[index] : NULL;
}

void xcselect_manpaths_free(void *manpaths)
{
    struct manpaths *m = manpaths;
    if (!m)
        return;
    for (unsigned long i = 0; i < m->n; i++)
        free(m->paths[i]);
    free(m);
}

bool xcselect_trigger_install_request(const char *tool)
{
    (void)tool;
    return false;
}

// xcrun

static const char usage[] =
    "Usage: xcrun [options] <tool name> ... arguments ...\n"
    "\n"
    "Find and execute the named command line tool from the active developer\n"
    "directory.\n"
    "\n"
    "The active developer directory can be set using `xcode-select`, or via the\n"
    "DEVELOPER_DIR environment variable. See the xcrun and xcode-select manual\n"
    "pages for more information.\n"
    "\n"
    "Options:\n"
    "  -h, --help                  show this help message and exit\n"
    "  --version                   show the xcrun version\n"
    "  -v, --verbose               show verbose logging output\n"
    "  --sdk <sdk name>            find the tool for the given SDK name\n"
    "  --toolchain <name>          find the tool for the given toolchain\n"
    "  -l, --log                   show commands to be executed (with --run)\n"
    "  -f, --find                  only find and print the tool path\n"
    "  -r, --run                   find and execute the tool (the default behavior)\n"
    "  -n, --no-cache              do not use the lookup cache\n"
    "  -k, --kill-cache            invalidate all existing cache entries\n"
    "  --show-sdk-path             show selected SDK install path\n"
    "  --show-sdk-version          show selected SDK version\n"
    "  --show-sdk-build-version    show selected SDK build version\n"
    "  --show-sdk-platform-path    show selected SDK platform path\n"
    "  --show-sdk-platform-version show selected SDK platform version\n"
    "  --show-toolchain-path       show selected SDK preferred toolchain path\n";

static void die(int code, const char *fmt, const char *arg)
{
    fprintf(stderr, "xcrun: error: ");
    fprintf(stderr, fmt, arg);
    fputc('\n', stderr);
    exit(code);
}

static void die_usage(const char *fmt, const char *arg)
{
    fprintf(stderr, "xcrun: error: ");
    fprintf(stderr, fmt, arg);
    fprintf(stderr, "\n%s", usage);
    exit(64);
}

// the toolchain directory for a name, falling back to the default one
static void toolchain_dir(const char *dev, const char *name, char *out, size_t size)
{
    if (name && *name) {
        if (name[0] == '/')
            snprintf(out, size, "%s", name);
        else if (has_suffix(name, ".xctoolchain"))
            snprintf(out, size, "%s/Toolchains/%s", dev, name);
        else
            snprintf(out, size, "%s/Toolchains/%s.xctoolchain", dev, name);
        if (is_dir(out))
            return;
    }
    snprintf(out, size, "%s/Toolchains/" DEFAULT_TOOLCHAIN ".xctoolchain", dev);
}

static bool find_tool(const char *dev, const char *tc, const char *platform, const char *tool, char *out, size_t size)
{
    char p[PATH_MAX];
    if (strchr(tool, '/')) {
        snprintf(out, size, "%s", tool);
        return is_exec(out);
    }
    const char *dirs[] = { "%s/usr/bin", "%s/usr/bin", "%s/Developer/usr/bin" };
    const char *bases[] = { tc, dev, platform };
    for (int i = 0; i < 3; i++) {
        if (!bases[i] || !*bases[i])
            continue;
        char fmt[64];
        snprintf(fmt, sizeof fmt, "%s/%%s", dirs[i]);
        snprintf(p, sizeof p, fmt, bases[i], tool);
        if (is_exec(p)) {
            snprintf(out, size, "%s", p);
            return true;
        }
    }
    const char *path = getenv("PATH");
    if (!path)
        path = "/usr/bin:/bin:/usr/sbin:/sbin";
    char *copy = strdup(path), *save = NULL;
    for (char *d = strtok_r(copy, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
        snprintf(p, sizeof p, "%s/%s", *d ? d : ".", tool);
        if (is_exec(p)) {
            snprintf(out, size, "%s", p);
            free(copy);
            return true;
        }
    }
    free(copy);
    return false;
}

static void add_path_var(const char *var, const char *add)
{
    const char *cur = getenv(var);
    if (!cur || !*cur) {
        setenv(var, add, 1);
        return;
    }
    char buf[PATH_MAX * 2];
    snprintf(buf, sizeof buf, "%s:%s", cur, add);
    setenv(var, buf, 1);
}

void xcselect_invoke_xcrun(const char *name, int argc, char *const *argv, int flags)
{
    (void)flags;
    // the shim hands over getprogname(), the process arguments say the same when it is not set
    if (!name || !*name)
        name = argc >= 0 && *_NSGetArgv() ? (*_NSGetArgv())[0] : "xcrun";
    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    if (*base == '-')
        base++;
    bool as_xcrun = strcmp(base, "xcrun") == 0;
    const char *sdk_name = NULL, *toolchain = NULL, *show = NULL;
    bool find = false, log = getenv("xcrun_log") != NULL, verbose = getenv("xcrun_verbose") != NULL;
    int i = 0;
    const char *tool = base;

    if (as_xcrun) {
        for (; i < argc; i++) {
            const char *a = argv[i];
            if (a[0] != '-' || strcmp(a, "-") == 0)
                break;
            if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
                fputs(usage, stdout);
                exit(0);
            } else if (!strcmp(a, "--version")) {
                puts("xcrun version 72.");
                exit(0);
            } else if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) {
                verbose = true;
            } else if (!strcmp(a, "-l") || !strcmp(a, "--log")) {
                log = true;
            } else if (!strcmp(a, "-f") || !strcmp(a, "--find")) {
                find = true;
            } else if (!strcmp(a, "-r") || !strcmp(a, "--run")) {
                find = false;
            } else if (!strcmp(a, "-n") || !strcmp(a, "--no-cache") || !strcmp(a, "-k") || !strcmp(a, "--kill-cache")) {
                continue;
            } else if (!strcmp(a, "--sdk") || !strcmp(a, "--toolchain")) {
                if (i + 1 >= argc)
                    die_usage("missing argument for option %s", a);
                if (a[2] == 's')
                    sdk_name = argv[++i];
                else
                    toolchain = argv[++i];
            } else if (!strncmp(a, "--show-", 7)) {
                show = a + 7;
            } else {
                die_usage("unrecognized option: %s", a);
            }
        }
        if (!show && i >= argc)
            die_usage("no utility name specified", "");
        if (show && i < argc)
            i = argc;
        tool = i < argc ? argv[i] : NULL;
    }

    char dev[PATH_MAX];
    bool from_env;
    if (!xcselect_get_developer_dir_path(dev, sizeof dev, &from_env, NULL, NULL)) {
        fprintf(stderr, "xcode-select: note: No developer tools were found, requesting install.\n"
                        "If developer tools are located at a non-default location on disk, use `sudo xcode-select --switch path/to/Xcode.app` to specify the Xcode that you wish to use for command line developer tools, and cancel the installation dialog.\n"
                        "See `man xcode-select` for more details.\n");
        exit(1);
    }
    if (from_env && !is_dir(dev))
        die(1, "missing DEVELOPER_DIR path: %s", dev);

    if (!toolchain)
        toolchain = getenv("TOOLCHAINS");
    char tc[PATH_MAX];
    toolchain_dir(dev, toolchain, tc, sizeof tc);

    bool explicit_sdk = sdk_name || (getenv("SDKROOT") && *getenv("SDKROOT"));
    if (!sdk_name)
        sdk_name = explicit_sdk ? getenv("SDKROOT") : "macosx";

    char sdk[PATH_MAX] = "", platform[PATH_MAX] = "";
    bool have_sdk = find_sdk(dev, sdk_name, sdk, platform, sizeof sdk);
    if (verbose)
        fprintf(stderr, "xcrun: note: DEVELOPER_DIR = '%s'\nxcrun: note: SDKROOT = '%s'\n", dev, have_sdk ? sdk : "");

    if (show) {
        char v[128];
        if (!strcmp(show, "toolchain-path")) {
            puts(tc);
            exit(0);
        }
        if (!have_sdk)
            die(1, "unable to lookup item 'Path' in SDK '%s'", sdk_name);
        if (!strcmp(show, "sdk-path")) {
            puts(sdk);
        } else if (!strcmp(show, "sdk-platform-path") && !platform[0]) {
            die(1, "unable to lookup item '%s' from command line tools installation", "PlatformPath");
        } else if (!strcmp(show, "sdk-platform-version") && !platform[0]) {
            die(1, "unable to lookup item '%s' from command line tools installation", "PlatformVersion");
        } else if (!strcmp(show, "sdk-platform-path")) {
            puts(platform);
        } else if (!strcmp(show, "sdk-version") || !strcmp(show, "sdk-platform-version")) {
            if (!sdk_version(sdk, v, sizeof v))
                die(1, "unable to lookup item 'Version' in SDK '%s'", sdk_name);
            puts(v);
        } else if (!strcmp(show, "sdk-build-version")) {
            if (!sdk_setting(sdk, "ProductBuildVersion", v, sizeof v))
                die(1, "unable to lookup item 'ProductBuildVersion' in SDK '%s'", sdk_name);
            puts(v);
        } else {
            die_usage("unrecognized option: --show-%s", show);
        }
        exit(0);
    }

    char path[PATH_MAX];
    if (!find_tool(dev, tc, have_sdk ? platform : NULL, tool, path, sizeof path)) {
        fprintf(stderr, "xcrun: error: unable to find utility \"%s\", not a developer tool or in PATH\n", tool);
        exit(72);
    }
    if (find) {
        puts(path);
        exit(0);
    }

    // build tools do not get the SDK, everything else does
    bool plain = !strcmp(tool, "xcodebuild") || !strcmp(tool, "make") || !strcmp(tool, "gnumake");
    if (!plain && have_sdk) {
        setenv("SDKROOT", sdk, 1);
        if (!explicit_sdk) {
            bool nostd = false;
            for (int k = i; k < argc; k++)
                if (!strcmp(argv[k], "-nostdinc") || !strcmp(argv[k], "-nostdsysteminc"))
                    nostd = true;
            if (!nostd)
                add_path_var("CPATH", "/usr/local/include");
            add_path_var("LIBRARY_PATH", "/usr/local/lib");
        }
    }

    int n = as_xcrun ? argc - i : argc + 1;
    char **av = calloc(n + 1, sizeof *av);
    av[0] = path;
    for (int k = 1; k < n; k++)
        av[k] = (char *)(as_xcrun ? argv[i + k] : argv[k - 1]);
    if (log) {
        fprintf(stderr, "env SDKROOT=%s", getenv("SDKROOT") ? getenv("SDKROOT") : "");
        for (int k = 0; k < n; k++)
            fprintf(stderr, " %s", av[k]);
        fputc('\n', stderr);
    }
    execv(path, av);
    fprintf(stderr, "xcrun: error: failed to execute %s\n", path);
    exit(1);
}
