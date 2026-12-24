// libcups.c - the CUPS client calls print dialogs make, on a system with no print server
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// there are no destinations, connections fail and requests get no response
// options and IPP attribute lists are real, since callers build them before asking the server

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

typedef struct cups_option_s {
    char *name;
    char *value;
} cups_option_t;

typedef struct cups_dest_s {
    char *name, *instance;
    int is_default;
    int num_options;
    cups_option_t *options;
} cups_dest_t;

typedef struct _http_s http_t;
typedef union _http_addr_u http_addr_t;
typedef struct _cups_dinfo_s cups_dinfo_t;
typedef struct cups_size_s cups_size_t;
typedef struct ppd_file_s ppd_file_t;
typedef struct ppd_attr_s ppd_attr_t;
typedef struct ppd_choice_s ppd_choice_t;
typedef struct ppd_option_s ppd_option_t;
typedef int (*cups_dest_cb_t)(void *user_data, unsigned flags, cups_dest_t *dest);
typedef int ipp_op_t, ipp_tag_t;

typedef struct ipp_attribute_s {
    struct ipp_attribute_s *next;
    ipp_tag_t group_tag, value_tag;
    char *name;
    int num_values;
    char **values;
} ipp_attribute_t;

typedef struct _ipp_s {
    ipp_op_t op;
    int request_id;
    ipp_attribute_t *attrs, *last;
} ipp_t;

enum { IPP_STATUS_ERROR_NOT_FOUND = 0x0406, IPP_STATUS_ERROR_SERVICE_UNAVAILABLE = 0x0503 };

static int sLastError;

int cupsLastError(void)
{
    return sLastError;
}

const char *cupsServer(void)
{
    const char *server = getenv("CUPS_SERVER");
    return server && *server ? server : "/private/var/run/cupsd";
}

int ippPort(void)
{
    return 631;
}

// no destinations exist
int cupsGetDests(cups_dest_t **dests)
{
    if (dests)
        *dests = NULL;
    return 0;
}

int cupsGetDests2(http_t *http, cups_dest_t **dests)
{
    (void)http;
    return cupsGetDests(dests);
}

cups_dest_t *cupsGetNamedDest(http_t *http, const char *name, const char *instance)
{
    (void)http;
    (void)name;
    (void)instance;
    sLastError = IPP_STATUS_ERROR_NOT_FOUND;
    return NULL;
}

// enumeration completes successfully with nothing to report
int cupsEnumDests(unsigned flags, int msec, int *cancel, unsigned type, unsigned mask, cups_dest_cb_t cb, void *user_data)
{
    (void)flags;
    (void)msec;
    (void)cancel;
    (void)type;
    (void)mask;
    (void)cb;
    (void)user_data;
    return 1;
}

static char *copyString(const char *s)
{
    return s ? strdup(s) : NULL;
}

void cupsFreeOptions(int num_options, cups_option_t *options)
{
    for (int i = 0; options && i < num_options; i++) {
        free(options[i].name);
        free(options[i].value);
    }
    free(options);
}

void cupsFreeDests(int num_dests, cups_dest_t *dests)
{
    for (int i = 0; dests && i < num_dests; i++) {
        free(dests[i].name);
        free(dests[i].instance);
        cupsFreeOptions(dests[i].num_options, dests[i].options);
    }
    free(dests);
}

static int matchesDestination(const cups_dest_t *dest, const char *name, const char *instance)
{
    if (!name)
        return dest->is_default;
    if (!dest->name || strcasecmp(dest->name, name))
        return 0;
    if (instance && dest->instance)
        return strcasecmp(dest->instance, instance) == 0;
    return instance == dest->instance;
}

cups_dest_t *cupsGetDest(const char *name, const char *instance, int num_dests, cups_dest_t *dests)
{
    for (int i = 0; dests && i < num_dests; i++) {
        if (matchesDestination(&dests[i], name, instance))
            return &dests[i];
    }
    return NULL;
}

int cupsRemoveDest(const char *name, const char *instance, int num_dests, cups_dest_t **dests)
{
    if (name == NULL || dests == NULL)
        return num_dests;
    cups_dest_t *dest = cupsGetDest(name, instance, num_dests, *dests);
    if (dest == NULL)
        return num_dests;
    free(dest->name);
    free(dest->instance);
    cupsFreeOptions(dest->num_options, dest->options);
    size_t remaining = (size_t)(num_dests - (dest - *dests) - 1);
    memmove(dest, dest + 1, remaining * sizeof(*dest));
    return num_dests - 1;
}

const char *cupsGetOption(const char *name, int num_options, cups_option_t *options)
{
    for (int i = 0; name && options && i < num_options; i++) {
        if (strcasecmp(options[i].name, name) == 0)
            return options[i].value;
    }
    return NULL;
}

int cupsCopyDest(cups_dest_t *dest, int num_dests, cups_dest_t **dests)
{
    if (dest == NULL || dests == NULL)
        return num_dests;
    cups_dest_t *list = realloc(*dests, (size_t)(num_dests + 1) * sizeof(cups_dest_t));
    if (list == NULL)
        return num_dests;
    cups_dest_t *d = &list[num_dests];
    d->name = copyString(dest->name);
    d->instance = copyString(dest->instance);
    d->is_default = dest->is_default;
    d->num_options = 0;
    d->options = dest->num_options ? calloc((size_t)dest->num_options, sizeof(cups_option_t)) : NULL;
    for (int i = 0; d->options && i < dest->num_options; i++) {
        d->options[i].name = copyString(dest->options[i].name);
        d->options[i].value = copyString(dest->options[i].value);
        d->num_options++;
    }
    *dests = list;
    return num_dests + 1;
}

http_t *cupsConnectDest(cups_dest_t *dest, unsigned flags, int msec, int *cancel, char *resource, size_t resourcesize,
                        cups_dest_cb_t cb, void *user_data)
{
    (void)dest;
    (void)flags;
    (void)msec;
    (void)cancel;
    (void)cb;
    (void)user_data;
    if (resource && resourcesize)
        resource[0] = 0;
    sLastError = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    return NULL;
}

cups_dinfo_t *cupsCopyDestInfo(http_t *http, cups_dest_t *dest)
{
    (void)http;
    (void)dest;
    sLastError = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    return NULL;
}

void cupsFreeDestInfo(cups_dinfo_t *dinfo)
{
    free(dinfo);
}

int cupsCheckDestSupported(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, const char *option, const char *value)
{
    (void)http;
    (void)dest;
    (void)dinfo;
    (void)option;
    (void)value;
    return 0;
}

int cupsGetDestMediaCount(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, unsigned flags)
{
    (void)http;
    (void)dest;
    (void)dinfo;
    (void)flags;
    return 0;
}

int cupsGetDestMediaByIndex(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, int n, unsigned flags, cups_size_t *size)
{
    (void)http;
    (void)dest;
    (void)dinfo;
    (void)n;
    (void)flags;
    (void)size;
    return 0;
}

int cupsGetDestMediaDefault(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, unsigned flags, cups_size_t *size)
{
    return cupsGetDestMediaByIndex(http, dest, dinfo, 0, flags, size);
}

const char *cupsLocalizeDestMedia(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, unsigned flags, cups_size_t *size)
{
    (void)http;
    (void)dest;
    (void)dinfo;
    (void)flags;
    (void)size;
    return NULL;
}

// connections are never made, so any http_t here is NULL or the caller's mistake
void httpClose(http_t *http)
{
    (void)http;
}

http_addr_t *httpGetAddress(http_t *http)
{
    (void)http;
    return NULL;
}

int httpAddrPort(http_addr_t *addr)
{
    return addr ? -1 : ippPort();
}

const char *httpGetHostname(http_t *http, char *s, int slen)
{
    (void)http;
    if (s == NULL || slen <= 0)
        return NULL;
    if (gethostname(s, (size_t)slen) != 0)
        return NULL;
    s[slen - 1] = 0;
    return s;
}

// IPP messages: attributes kept in order, each a name and its string values
ipp_t *ippNewRequest(ipp_op_t op)
{
    static int requestID;
    ipp_t *ipp = calloc(1, sizeof(*ipp));
    if (ipp) {
        ipp->op = op;
        ipp->request_id = ++requestID;
    }
    return ipp;
}

void ippDelete(ipp_t *ipp)
{
    if (ipp == NULL)
        return;
    for (ipp_attribute_t *a = ipp->attrs, *next; a; a = next) {
        next = a->next;
        for (int i = 0; i < a->num_values; i++)
            free(a->values[i]);
        free(a->values);
        free(a->name);
        free(a);
    }
    free(ipp);
}

ipp_attribute_t *ippAddStrings(ipp_t *ipp, ipp_tag_t group, ipp_tag_t value_tag, const char *name, int num_values,
                               const char *language, const char *const *values)
{
    (void)language;
    if (ipp == NULL || name == NULL || num_values < 1)
        return NULL;
    ipp_attribute_t *a = calloc(1, sizeof(*a));
    if (a == NULL)
        return NULL;
    a->group_tag = group;
    a->value_tag = value_tag;
    a->name = strdup(name);
    a->values = calloc((size_t)num_values, sizeof(char *));
    for (int i = 0; a->values && i < num_values; i++)
        a->values[i] = copyString(values ? values[i] : NULL);
    a->num_values = a->values ? num_values : 0;
    if (ipp->last)
        ipp->last->next = a;
    else
        ipp->attrs = a;
    ipp->last = a;
    return a;
}

ipp_attribute_t *ippAddString(ipp_t *ipp, ipp_tag_t group, ipp_tag_t value_tag, const char *name, const char *language,
                              const char *value)
{
    return ippAddStrings(ipp, group, value_tag, name, 1, language, &value);
}

ipp_attribute_t *ippFindAttribute(ipp_t *ipp, const char *name, ipp_tag_t type)
{
    (void)type;
    for (ipp_attribute_t *a = ipp && name ? ipp->attrs : NULL; a; a = a->next) {
        if (strcmp(a->name, name) == 0)
            return a;
    }
    return NULL;
}

int ippGetCount(ipp_attribute_t *attr)
{
    return attr ? attr->num_values : 0;
}

const char *ippGetString(ipp_attribute_t *attr, int element, const char **language)
{
    if (language)
        *language = NULL;
    return attr && element >= 0 && element < attr->num_values ? attr->values[element] : NULL;
}

// there is no server to send a request to, the request is consumed as cupsDoRequest does
ipp_t *cupsDoRequest(http_t *http, ipp_t *request, const char *resource)
{
    (void)http;
    (void)resource;
    ippDelete(request);
    sLastError = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    return NULL;
}

// the rest of the client calls Chromium's printing makes: integer, range and boolean values are kept as their text,
// collections as empty placeholders
#include <stdio.h>

enum { IPP_TAG_INTEGER = 0x21, IPP_TAG_BOOLEAN = 0x22, IPP_TAG_RANGE = 0x33, IPP_TAG_BEGIN_COLLECTION = 0x34 };
enum { HTTP_STATUS_ERROR = -1 };

static __thread ipp_attribute_t *sCursor;

const char *cupsUser(void)
{
    const char *user = getenv("USER");
    return user ? user : "root";
}

const char *cupsUserAgent(void)
{
    return "CUPS/2.3";
}

const char *cupsLastErrorString(void)
{
    return "no print server";
}

http_t *httpConnect2(const char *host, int port, void *addrlist, int family, int encryption, int blocking, int msec, int *cancel)
{
    errno = ECONNREFUSED;
    return NULL;
}

http_t *httpConnectEncrypt(const char *host, int port, int encryption)
{
    return httpConnect2(host, port, NULL, 0, encryption, 1, 0, NULL);
}

// This client has no live HTTP connection to configure.
void httpBlocking(http_t *http, int blocking)
{
}

int httpError(http_t *http)
{
    return http ? ENOTCONN : EINVAL;
}

const char *cupsGetPPD2(http_t *http, const char *name)
{
    sLastError = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    return NULL;
}

const char *cupsGetPPD(const char *name)
{
    return cupsGetPPD2(NULL, name);
}

// The no-server client has no PPD parser or PPD objects.
enum { PPD_OK = 0, PPD_FILE_OPEN_ERROR = 1 };
static __thread int sPPDError;

ppd_file_t *ppdOpenFd(int fd)
{
    if (fd >= 0)
        close(fd);
    sPPDError = PPD_FILE_OPEN_ERROR;
    errno = ENOTSUP;
    return NULL;
}

ppd_file_t *ppdOpenFile(const char *filename)
{
    (void)filename;
    return NULL;
}

int ppdLastError(int *line)
{
    if (line)
        *line = 0;
    return sPPDError;
}

const char *ppdErrorString(int status)
{
    if (status == PPD_OK)
        return "OK";
    return status == PPD_FILE_OPEN_ERROR ? "Unable to open PPD file" : "Unknown PPD error";
}

void ppdClose(ppd_file_t *ppd)
{
}

ppd_attr_t *ppdFindAttr(ppd_file_t *ppd, const char *name, const char *specifier)
{
    return NULL;
}

ppd_choice_t *ppdFindChoice(ppd_option_t *option, const char *choice)
{
    return NULL;
}

ppd_choice_t *ppdFindMarkedChoice(ppd_file_t *ppd, const char *keyword)
{
    return NULL;
}

ppd_option_t *ppdFindOption(ppd_file_t *ppd, const char *keyword)
{
    return NULL;
}

void ppdMarkDefaults(ppd_file_t *ppd)
{
}

int cupsMarkOptions(ppd_file_t *ppd, int num_options, cups_option_t *options)
{
    return 0;
}

int cupsSendRequest(http_t *http, ipp_t *request, const char *resource, size_t length)
{
    sLastError = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    return HTTP_STATUS_ERROR;
}

int cupsWriteRequestData(http_t *http, const char *buffer, size_t length)
{
    return HTTP_STATUS_ERROR;
}

ipp_t *cupsGetResponse(http_t *http, const char *resource)
{
    sLastError = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    return NULL;
}

int cupsCancelJob2(http_t *http, const char *name, int job_id, int purge)
{
    sLastError = IPP_STATUS_ERROR_NOT_FOUND;
    return IPP_STATUS_ERROR_NOT_FOUND;
}

ipp_attribute_t *cupsFindDestDefault(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, const char *option)
{
    return NULL;
}

ipp_attribute_t *cupsFindDestSupported(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, const char *option)
{
    return NULL;
}

const char *cupsLocalizeDestValue(http_t *http, cups_dest_t *dest, cups_dinfo_t *dinfo, const char *option, const char *value)
{
    return value;
}

void *pwgMediaForSize(int width, int length)
{
    return NULL;
}

ipp_t *ippNew(void)
{
    return ippNewRequest(0);
}

int ippSetVersion(ipp_t *ipp, int major, int minor)
{
    return ipp != NULL;
}

int ippGetStatusCode(ipp_t *ipp)
{
    return ipp ? ipp->op : IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
}

int ippValidateAttributes(ipp_t *ipp)
{
    return 1;
}

static ipp_attribute_t *addFormatted(ipp_t *ipp, ipp_tag_t group, ipp_tag_t tag, const char *name, int num_values,
                                     const int *values, const int *uppers)
{
    char **text = calloc(num_values > 0 ? (size_t)num_values : 1, sizeof(char *));
    ipp_attribute_t *a = NULL;

    if (text == NULL)
        return NULL;
    for (int i = 0; i < num_values; i++) {
        char buf[32];
        if (uppers)
            snprintf(buf, sizeof(buf), "%d-%d", values[i], uppers[i]);
        else
            snprintf(buf, sizeof(buf), "%d", values ? values[i] : 0);
        text[i] = strdup(buf);
    }
    a = ippAddStrings(ipp, group, tag, name, num_values, NULL, (const char *const *)text);
    for (int i = 0; i < num_values; i++)
        free(text[i]);
    free(text);
    return a;
}

ipp_attribute_t *ippAddInteger(ipp_t *ipp, ipp_tag_t group, ipp_tag_t value_tag, const char *name, int value)
{
    return addFormatted(ipp, group, value_tag, name, 1, &value, NULL);
}

ipp_attribute_t *ippAddBoolean(ipp_t *ipp, ipp_tag_t group, const char *name, char value)
{
    int v = value != 0;
    return addFormatted(ipp, group, IPP_TAG_BOOLEAN, name, 1, &v, NULL);
}

ipp_attribute_t *ippAddRange(ipp_t *ipp, ipp_tag_t group, const char *name, int lower, int upper)
{
    return addFormatted(ipp, group, IPP_TAG_RANGE, name, 1, &lower, &upper);
}

ipp_attribute_t *ippAddCollection(ipp_t *ipp, ipp_tag_t group, const char *name, ipp_t *value)
{
    return addFormatted(ipp, group, IPP_TAG_BEGIN_COLLECTION, name, 1, NULL, NULL);
}

ipp_attribute_t *ippAddCollections(ipp_t *ipp, ipp_tag_t group, const char *name, int num_values, const ipp_t **values)
{
    return addFormatted(ipp, group, IPP_TAG_BEGIN_COLLECTION, name, num_values, NULL, NULL);
}

ipp_t *ippGetCollection(ipp_attribute_t *attr, int element)
{
    return NULL;
}

int ippGetInteger(ipp_attribute_t *attr, int element)
{
    const char *s = ippGetString(attr, element, NULL);
    return s ? atoi(s) : 0;
}

int ippGetRange(ipp_attribute_t *attr, int element, int *upper)
{
    const char *s = ippGetString(attr, element, NULL);
    const char *dash = s ? strchr(s + 1, '-') : NULL;
    if (upper)
        *upper = dash ? atoi(dash + 1) : 0;
    return s ? atoi(s) : 0;
}

int ippGetResolution(ipp_attribute_t *attr, int element, int *yres, int *units)
{
    if (yres)
        *yres = 0;
    if (units)
        *units = 0;
    return 0;
}

const char *ippGetName(ipp_attribute_t *attr)
{
    return attr ? attr->name : NULL;
}

ipp_tag_t ippGetGroupTag(ipp_attribute_t *attr)
{
    return attr ? attr->group_tag : 0;
}

ipp_attribute_t *ippFirstAttribute(ipp_t *ipp)
{
    sCursor = ipp ? ipp->attrs : NULL;
    return sCursor;
}

ipp_attribute_t *ippNextAttribute(ipp_t *ipp)
{
    sCursor = sCursor ? sCursor->next : NULL;
    return sCursor;
}

ipp_attribute_t *ippCopyAttribute(ipp_t *dst, ipp_attribute_t *src, int quickcopy)
{
    if (dst == NULL || src == NULL)
        return NULL;
    return ippAddStrings(dst, src->group_tag, src->value_tag, src->name, src->num_values, NULL, (const char *const *)src->values);
}

int ippDeleteAttribute(ipp_t *ipp, ipp_attribute_t *attr)
{
    ipp_attribute_t *prev = NULL;

    if (ipp == NULL || attr == NULL)
        return 0;
    for (ipp_attribute_t *a = ipp->attrs; a; prev = a, a = a->next) {
        if (a != attr)
            continue;
        if (prev)
            prev->next = a->next;
        else
            ipp->attrs = a->next;
        if (ipp->last == a)
            ipp->last = prev;
        if (sCursor == a)
            sCursor = prev;
        for (int i = 0; i < a->num_values; i++)
            free(a->values[i]);
        free(a->values);
        free(a->name);
        free(a);
        return 1;
    }
    return 0;
}

int cupsAddOption(const char *name, const char *value, int num_options, cups_option_t **options)
{
    if (name == NULL || value == NULL || options == NULL)
        return num_options;
    for (int i = 0; i < num_options; i++) {
        if (strcasecmp((*options)[i].name, name) == 0) {
            free((*options)[i].value);
            (*options)[i].value = copyString(value);
            return num_options;
        }
    }
    cups_option_t *list = realloc(*options, (size_t)(num_options + 1) * sizeof(cups_option_t));
    if (list == NULL)
        return num_options;
    list[num_options].name = copyString(name);
    list[num_options].value = copyString(value);
    *options = list;
    return num_options + 1;
}

// name=value pairs with spaces between them, a value may be quoted, a name alone is a switch turned on
int cupsParseOptions(const char *arg, int num_options, cups_option_t **options)
{
    char *copy = arg && options ? strdup(arg) : NULL, *p = copy;

    while (p && *p) {
        char *name, *value = "true", *out;

        while (*p == ' ' || *p == '\t' || *p == '\n')
            p++;
        if (*p == 0)
            break;
        name = p;
        p += strcspn(p, "= \t\n");
        if (*p == '=') {
            *p++ = 0;
            value = out = p;
            for (char quote = 0; *p && (quote || !strchr(" \t\n", *p)); p++) {
                if (quote ? *p == quote : *p == '\'' || *p == '"')
                    quote = quote ? 0 : *p;
                else {
                    if (*p == '\\' && p[1])
                        p++;
                    *out++ = *p;
                }
            }
            if (*p)
                p++;
            *out = 0;
        } else if (*p) {
            *p++ = 0;
        }
        num_options = cupsAddOption(name, value, num_options, options);
    }
    free(copy);
    return num_options;
}
