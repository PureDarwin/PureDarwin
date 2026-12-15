// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PlistBuddy: read and edit a property list with colon separated entries (":CFBundleVersion",
// ":Array:0"), the command set of macOS's /usr/libexec/PlistBuddy: Help, Exit, Save, Revert, Clear,
// Print, Set, Add, Copy, Delete, Merge, Import. -c runs commands, without it commands come from stdin

#include "plistcommon.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char *path;
static CFMutableDictionaryRef root;
static CFPropertyListFormat format = kCFPropertyListXMLFormat_v1_0;
static int dirty, xml_print;

static void help(void)
{
    puts("Command Format:\n"
         "    Help - Prints this information\n"
         "    Exit - Exits the program, changes are not saved to the file\n"
         "    Save - Saves the current changes to the file\n"
         "    Revert - Reloads the last saved version of the file\n"
         "    Clear [<Type>] - Clears out all existing entries, and creates root of Type\n"
         "    Print [<Entry>] - Prints value of Entry.  Otherwise, prints file\n"
         "    Set <Entry> <Value> - Sets the value at Entry to Value\n"
         "    Add <Entry> <Type> [<Value>] - Adds Entry to the plist, with value Value\n"
         "    Copy <EntrySrc> <EntryDst> - Copies the EntrySrc property to EntryDst\n"
         "    Delete <Entry> - Deletes Entry from the plist\n"
         "    Merge <file.plist> [<Entry>] - Adds the contents of file.plist to Entry\n"
         "    Import <Entry> <file> - Creates or sets Entry the contents of file\n"
         "\n"
         "Entry Format:\n"
         "    Entries consist of property key names delimited by colons.  Array items\n"
         "    are specified by a zero-based integer index.  Examples:\n"
         "        :CFBundleShortVersionString\n"
         "        :CFBundleDocumentTypes:2:CFBundleTypeExtensions\n"
         "\n"
         "Types:\n"
         "    string\n"
         "    array\n"
         "    dict\n"
         "    bool\n"
         "    real\n"
         "    integer\n"
         "    date\n"
         "    data\n"
         "\n"
         "Examples:\n"
         "    Set :CFBundleIdentifier com.apple.plistbuddy\n"
         "        Sets the CFBundleIdentifier property to com.apple.plistbuddy\n"
         "    Add :CFBundleGetInfoString string \"App version 1.0.1\"\n"
         "        Adds the CFBundleGetInfoString property to the plist\n"
         "    Add :CFBundleDocumentTypes: dict\n"
         "        Adds a new item of type dict to the CFBundleDocumentTypes array\n"
         "    Add :CFBundleDocumentTypes:0 dict\n"
         "        Adds the new item to the beginning of the array\n"
         "    Delete :CFBundleDocumentTypes:0 dict\n"
         "        Deletes the FIRST item in the array\n"
         "    Delete :CFBundleDocumentTypes\n"
         "        Deletes the ENTIRE CFBundleDocumentTypes array\n");
}

static CFMutableDictionaryRef empty_dict(void)
{
    return CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static int load_file(int announce)
{
    CFPropertyListRef pl;

    if (root != NULL)
        CFRelease(root);
    root = NULL;
    if (access(path, F_OK) != 0) {
        if (announce)
            printf("File Doesn't Exist, Will Create: %s\n", path);
        root = empty_dict();
        return 1;
    }
    pl = pl_load(path, &format, NULL);
    if (pl == NULL) {
        fprintf(stderr, "Error Reading File: %s\n", path);
        return 0;
    }
    root = (CFMutableDictionaryRef)pl;
    return 1;
}

static int save_file(void)
{
    if (pl_save(path, root, format == kCFPropertyListOpenStepFormat ? kCFPropertyListXMLFormat_v1_0 : format) != 0) {
        fprintf(stderr, "Error Writing File: %s\n", path);
        return 0;
    }
    dirty = 0;
    return 1;
}

// entry components; a trailing empty component (":Array:") means append
static int split_entry(const char *entry, char ***out)
{
    char **parts = calloc(strlen(entry) + 2, sizeof(char *));
    int n = 0;
    const char *p = entry;

    if (*p == ':')
        p++;
    if (*p == 0) {
        *out = parts;
        return 0;
    }
    for (;;) {
        const char *c = strchr(p, ':');
        size_t len = c != NULL ? (size_t)(c - p) : strlen(p);
        parts[n] = malloc(len + 1);
        memcpy(parts[n], p, len);
        parts[n++][len] = 0;
        if (c == NULL)
            break;
        p = c + 1;
    }
    *out = parts;
    return n;
}

static void free_parts(char **parts, int n)
{
    for (int i = 0; i < n; i++)
        free(parts[i]);
    free(parts);
}

static CFTypeRef child(CFTypeRef cur, const char *name)
{
    if (cur == NULL)
        return NULL;
    if (CFGetTypeID(cur) == CFDictionaryGetTypeID()) {
        CFStringRef k = pl_cfstr(name);
        CFTypeRef v = CFDictionaryGetValue(cur, k);
        CFRelease(k);
        return v;
    }
    if (CFGetTypeID(cur) == CFArrayGetTypeID()) {
        char *end;
        long i = strtol(name, &end, 10);
        if (*name == 0 || *end != 0 || i < 0 || i >= CFArrayGetCount(cur))
            return NULL;
        return CFArrayGetValueAtIndex(cur, i);
    }
    return NULL;
}

static CFTypeRef walk(char **parts, int n)
{
    CFTypeRef cur = root;

    for (int i = 0; i < n && cur != NULL; i++)
        cur = child(cur, parts[i]);
    return cur;
}

static void indent(int n)
{
    while (n-- > 0)
        fputs("    ", stdout);
}

static void print_value(CFTypeRef v, int depth)
{
    CFTypeID t = CFGetTypeID(v);

    if (t == CFStringGetTypeID()) {
        char *c = pl_cstr(v);
        fputs(c, stdout);
        free(c);
    } else if (t == CFBooleanGetTypeID()) {
        fputs(CFBooleanGetValue(v) ? "true" : "false", stdout);
    } else if (t == CFNumberGetTypeID()) {
        if (CFNumberIsFloatType(v)) {
            double d;
            CFNumberGetValue(v, kCFNumberDoubleType, &d);
            printf("%f", d);
        } else {
            long long l;
            CFNumberGetValue(v, kCFNumberLongLongType, &l);
            printf("%lld", l);
        }
    } else if (t == CFDateGetTypeID()) {
        time_t tt = (time_t)(CFDateGetAbsoluteTime(v) + kCFAbsoluteTimeIntervalSince1970);
        char buf[64];
        strftime(buf, sizeof(buf), "%a %b %d %H:%M:%S %Z %Y", localtime(&tt));
        fputs(buf, stdout);
    } else if (t == CFDataGetTypeID()) {
        fwrite(CFDataGetBytePtr(v), 1, (size_t)CFDataGetLength(v), stdout);
    } else if (t == CFArrayGetTypeID()) {
        puts("Array {");
        for (CFIndex i = 0; i < CFArrayGetCount(v); i++) {
            indent(depth + 1);
            print_value(CFArrayGetValueAtIndex(v, i), depth + 1);
            putchar('\n');
        }
        indent(depth);
        putchar('}');
    } else if (t == CFDictionaryGetTypeID()) {
        CFIndex n = CFDictionaryGetCount(v);
        const void **keys = malloc(sizeof(void *) * (size_t)(n + 1));
        const void **vals = malloc(sizeof(void *) * (size_t)(n + 1));
        CFDictionaryGetKeysAndValues(v, keys, vals);
        puts("Dict {");
        for (CFIndex i = 0; i < n; i++) {
            char *k = pl_cstr(keys[i]);
            indent(depth + 1);
            printf("%s = ", k);
            free(k);
            print_value(vals[i], depth + 1);
            putchar('\n');
        }
        free(keys);
        free(vals);
        indent(depth);
        putchar('}');
    }
}

static CFTypeRef make_value(const char *type, const char *value)
{
    if (!strcasecmp(type, "string"))
        return pl_cfstr(value != NULL ? value : "");
    if (!strcasecmp(type, "array"))
        return CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    if (!strcasecmp(type, "dict"))
        return empty_dict();
    if (!strcasecmp(type, "bool")) {
        int b = value != NULL ? pl_parse_bool(value) : 0;
        return b < 0 ? NULL : CFRetain(b ? kCFBooleanTrue : kCFBooleanFalse);
    }
    if (!strcasecmp(type, "real")) {
        double d = value != NULL ? strtod(value, NULL) : 0;
        return CFNumberCreate(NULL, kCFNumberDoubleType, &d);
    }
    if (!strcasecmp(type, "integer")) {
        long long l = value != NULL ? strtoll(value, NULL, 0) : 0;
        return CFNumberCreate(NULL, kCFNumberLongLongType, &l);
    }
    if (!strcasecmp(type, "date")) {
        if (value == NULL)
            return CFDateCreate(NULL, CFAbsoluteTimeGetCurrent());
        return pl_parse_date(value);
    }
    if (!strcasecmp(type, "data"))
        return CFDataCreate(NULL, (const UInt8 *)(value != NULL ? value : ""), value != NULL ? (CFIndex)strlen(value) : 0);
    return NULL;
}

// a new value of the same type as old, from the text given to Set
static CFTypeRef value_like(CFTypeRef old, const char *value)
{
    CFTypeID t = CFGetTypeID(old);

    if (t == CFStringGetTypeID())
        return make_value("string", value);
    if (t == CFBooleanGetTypeID())
        return make_value("bool", value);
    if (t == CFNumberGetTypeID())
        return make_value(CFNumberIsFloatType(old) ? "real" : "integer", value);
    if (t == CFDateGetTypeID())
        return make_value("date", value);
    if (t == CFDataGetTypeID())
        return make_value("data", value);
    return NULL;
}

// place v at the entry, inserting into arrays; replace says Set semantics
static int put(char **parts, int n, CFTypeRef v, int add, const char *cmd, const char *entry)
{
    CFTypeRef parent = walk(parts, n - 1);
    const char *last = parts[n - 1];

    if (parent == NULL) {
        fprintf(stderr, "%s: Entry, \"%s\", Does Not Exist\n", cmd, entry);
        return 0;
    }
    if (CFGetTypeID(parent) == CFDictionaryGetTypeID()) {
        CFStringRef k = pl_cfstr(last);
        if (add && CFDictionaryContainsKey(parent, k)) {
            fprintf(stderr, "%s: \"%s\" Entry Already Exists\n", cmd, entry);
            CFRelease(k);
            return 0;
        }
        CFDictionarySetValue((CFMutableDictionaryRef)parent, k, v);
        CFRelease(k);
        return 1;
    }
    if (CFGetTypeID(parent) == CFArrayGetTypeID()) {
        CFIndex count = CFArrayGetCount(parent);
        char *end;
        long i = *last == 0 ? count : strtol(last, &end, 10);
        if ((*last != 0 && *end != 0) || i < 0 || i > count || (!add && i == count)) {
            fprintf(stderr, "%s: Entry, \"%s\", Does Not Exist\n", cmd, entry);
            return 0;
        }
        if (add)
            CFArrayInsertValueAtIndex((CFMutableArrayRef)parent, i, v);
        else
            CFArraySetValueAtIndex((CFMutableArrayRef)parent, i, v);
        return 1;
    }
    fprintf(stderr, "%s: Entry, \"%s\", Does Not Exist\n", cmd, entry);
    return 0;
}

// split a command line into words, double and single quotes group, backslash escapes
static int split_words(const char *line, char **words, int max)
{
    int n = 0;
    const char *p = line;

    while (*p && n < max) {
        char *w;
        size_t len = 0;
        char q = 0;
        while (isspace((unsigned char)*p))
            p++;
        if (*p == 0)
            break;
        w = malloc(strlen(p) + 1);
        while (*p && (q || !isspace((unsigned char)*p))) {
            if (q && *p == q) {
                q = 0;
            } else if (!q && (*p == '"' || *p == '\'')) {
                q = *p;
            } else if (*p == '\\' && p[1] != 0 && q != '\'') {
                w[len++] = *++p;
            } else {
                w[len++] = *p;
            }
            p++;
        }
        w[len] = 0;
        words[n++] = w;
    }
    return n;
}

// 1 ok, 0 failed, -1 exit
static int run(const char *line)
{
    char *w[16];
    int nw = split_words(line, w, 16), ok = 1;
    char **parts = NULL;
    int np = 0;
    const char *cmd;

    if (nw == 0)
        return 1;
    cmd = w[0];
    if (nw > 1)
        np = split_entry(w[1], &parts);

    if (!strcasecmp(cmd, "help")) {
        help();
    } else if (!strcasecmp(cmd, "exit") || !strcasecmp(cmd, "quit") || !strcasecmp(cmd, "bye")) {
        ok = -1;
    } else if (!strcasecmp(cmd, "save")) {
        puts("Saving...");
        ok = save_file();
    } else if (!strcasecmp(cmd, "revert")) {
        puts("Reverting to last saved state...");
        ok = load_file(0);
        dirty = 0;
    } else if (!strcasecmp(cmd, "clear")) {
        CFTypeRef v = make_value(nw > 1 ? w[1] : "dict", NULL);
        if (v == NULL || (CFGetTypeID(v) != CFDictionaryGetTypeID() && CFGetTypeID(v) != CFArrayGetTypeID())) {
            fprintf(stderr, "Clear: Invalid Type\n");
            ok = 0;
        } else {
            puts("Initializing Plist...");
            CFRelease(root);
            root = (CFMutableDictionaryRef)v;
            dirty = 1;
        }
    } else if (!strcasecmp(cmd, "print")) {
        CFTypeRef v = nw > 1 ? walk(parts, np) : root;
        if (v == NULL) {
            fprintf(stderr, "Print: Entry, \"%s\", Does Not Exist\n", w[1]);
            ok = 0;
        } else if (xml_print) {
            CFDataRef d = pl_serialize(v, kCFPropertyListXMLFormat_v1_0);
            fwrite(CFDataGetBytePtr(d), 1, (size_t)CFDataGetLength(d), stdout);
            CFRelease(d);
        } else {
            print_value(v, 0);
            putchar('\n');
        }
    } else if (!strcasecmp(cmd, "set")) {
        CFTypeRef old, v;
        if (nw < 3 || np == 0) {
            fprintf(stderr, "Set: Invalid Arguments\n");
            ok = 0;
        } else if ((old = walk(parts, np)) == NULL) {
            fprintf(stderr, "Set: Entry, \"%s\", Does Not Exist\n", w[1]);
            ok = 0;
        } else if ((v = value_like(old, w[2])) == NULL) {
            fprintf(stderr, "Set: Cannot Perform Set On Containers\n");
            ok = 0;
        } else {
            ok = put(parts, np, v, 0, "Set", w[1]);
            CFRelease(v);
            dirty |= ok;
        }
    } else if (!strcasecmp(cmd, "add")) {
        CFTypeRef v;
        if (nw < 3 || np == 0) {
            fprintf(stderr, "Add: Invalid Arguments\n");
            ok = 0;
        } else if ((v = make_value(w[2], nw > 3 ? w[3] : NULL)) == NULL) {
            fprintf(stderr, "Unrecognized Type: %s\n", w[2]);
            ok = 0;
        } else {
            ok = put(parts, np, v, 1, "Add", w[1]);
            CFRelease(v);
            dirty |= ok;
        }
    } else if (!strcasecmp(cmd, "copy")) {
        CFTypeRef src = np > 0 ? walk(parts, np) : NULL;
        if (nw < 3 || src == NULL) {
            fprintf(stderr, "Copy: Entry, \"%s\", Does Not Exist\n", nw > 1 ? w[1] : "");
            ok = 0;
        } else {
            char **dparts;
            int dn = split_entry(w[2], &dparts);
            CFPropertyListRef c = CFPropertyListCreateDeepCopy(NULL, src, kCFPropertyListMutableContainersAndLeaves);
            ok = dn > 0 && put(dparts, dn, c, 1, "Copy", w[2]);
            CFRelease(c);
            free_parts(dparts, dn);
            dirty |= ok;
        }
    } else if (!strcasecmp(cmd, "delete") || !strcasecmp(cmd, "remove")) {
        CFTypeRef parent = np > 0 ? walk(parts, np - 1) : NULL;
        CFTypeRef v = np > 0 ? walk(parts, np) : NULL;
        if (v == NULL || parent == NULL) {
            fprintf(stderr, "Delete: Entry, \"%s\", Does Not Exist\n", nw > 1 ? w[1] : "");
            ok = 0;
        } else {
            if (CFGetTypeID(parent) == CFDictionaryGetTypeID()) {
                CFStringRef k = pl_cfstr(parts[np - 1]);
                CFDictionaryRemoveValue((CFMutableDictionaryRef)parent, k);
                CFRelease(k);
            } else {
                CFArrayRemoveValueAtIndex((CFMutableArrayRef)parent, strtol(parts[np - 1], NULL, 10));
            }
            dirty = 1;
        }
    } else if (!strcasecmp(cmd, "merge")) {
        CFPropertyListRef src;
        CFTypeRef dst;
        char **dparts = NULL;
        int dn = nw > 2 ? split_entry(w[2], &dparts) : 0;
        if (nw < 2 || (src = pl_load(w[1], NULL, NULL)) == NULL) {
            fprintf(stderr, "Merge: Error Reading File: %s\n", nw > 1 ? w[1] : "");
            ok = 0;
        } else if ((dst = walk(dparts, dn)) == NULL) {
            fprintf(stderr, "Merge: Entry, \"%s\", Does Not Exist\n", w[2]);
            CFRelease(src);
            ok = 0;
        } else {
            if (CFGetTypeID(dst) == CFDictionaryGetTypeID() && CFGetTypeID(src) == CFDictionaryGetTypeID()) {
                CFIndex n = CFDictionaryGetCount(src);
                const void **keys = malloc(sizeof(void *) * (size_t)(n + 1));
                const void **vals = malloc(sizeof(void *) * (size_t)(n + 1));
                CFDictionaryGetKeysAndValues(src, keys, vals);
                for (CFIndex i = 0; i < n; i++) {
                    if (CFDictionaryContainsKey(dst, keys[i])) {
                        char *k = pl_cstr(keys[i]);
                        fprintf(stderr, "Duplicate Entry Was Skipped: %s\n", k);
                        free(k);
                    } else {
                        CFDictionarySetValue((CFMutableDictionaryRef)dst, keys[i], vals[i]);
                    }
                }
                free(keys);
                free(vals);
            } else if (CFGetTypeID(dst) == CFArrayGetTypeID()) {
                if (CFGetTypeID(src) == CFArrayGetTypeID())
                    CFArrayAppendArray((CFMutableArrayRef)dst, src, CFRangeMake(0, CFArrayGetCount(src)));
                else
                    CFArrayAppendValue((CFMutableArrayRef)dst, src);
            } else {
                fprintf(stderr, "Merge: Can't Add dictionary Entries To Non-Container\n");
                ok = 0;
            }
            CFRelease(src);
            dirty |= ok;
        }
        if (dparts != NULL)
            free_parts(dparts, dn);
    } else if (!strcasecmp(cmd, "import")) {
        CFDataRef d;
        if (nw < 3 || np == 0 || (d = pl_read_file(w[2])) == NULL) {
            fprintf(stderr, "Import: Error Reading File: %s\n", nw > 2 ? w[2] : "");
            ok = 0;
        } else {
            CFTypeRef old = walk(parts, np);
            ok = put(parts, np, d, old == NULL, "Import", w[1]);
            CFRelease(d);
            dirty |= ok;
        }
    } else {
        fprintf(stderr, "Unrecognized Command\n");
        ok = 0;
    }
    if (parts != NULL)
        free_parts(parts, np);
    for (int i = 0; i < nw; i++)
        free(w[i]);
    return ok;
}

int main(int argc, char **argv)
{
    const char *cmds[64];
    int ncmds = 0, i, rc = 0;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc && ncmds < 64) {
            cmds[ncmds++] = argv[++i];
        } else if (!strcmp(argv[i], "-x")) {
            xml_print = 1;
        } else if (!strcmp(argv[i], "-h")) {
            help();
            return 0;
        } else {
            break;
        }
    }
    if (i != argc - 1) {
        fputs("Usage: PlistBuddy [-cxh] <file.plist>\n"
              "    -c \"<command>\" execute command, otherwise run in interactive mode\n"
              "    -x output will be in the form of an xml plist where appropriate\n"
              "    -h print the complete help info, with command guide\n", stderr);
        return 1;
    }
    path = argv[i];
    if (!load_file(1))
        return 1;
    if (ncmds > 0) {
        for (int c = 0; c < ncmds; c++) {
            int r = run(cmds[c]);
            if (r == 0)
                rc = 1;
            if (r < 0)
                return rc;
        }
        if (dirty && !save_file())
            rc = 1;
        return rc;
    }
    for (;;) {
        char line[4096];
        fputs("Command: ", stdout);
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL)
            break;
        line[strcspn(line, "\n")] = 0;
        if (run(line) < 0)
            break;
    }
    return 0;
}
