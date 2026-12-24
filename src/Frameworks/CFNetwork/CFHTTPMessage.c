// CFHTTPMessage.c - HTTP messages as header tables and bodies, Basic authentication, host lookups through getaddrinfo
// and the stream and HTTP property names
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A message is a CF dictionary underneath: its start line parts, a header table with the names as given and a
// body. Bytes appended to an empty message are parsed as they arrive. CFHTTPAuthentication knows Basic only, the
// other schemes are reported as not valid so a caller falls back. A host resolves when asked, on the calling thread.

#include <CoreFoundation/CoreFoundation.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

const CFStringRef kCFHTTPVersion1_0 = CFSTR("HTTP/1.0");
const CFStringRef kCFHTTPVersion1_1 = CFSTR("HTTP/1.1");
const CFStringRef kCFHTTPAuthenticationSchemeBasic = CFSTR("Basic");
const CFStringRef kCFHTTPAuthenticationSchemeDigest = CFSTR("Digest");
const CFStringRef kCFHTTPAuthenticationSchemeNTLM = CFSTR("NTLM");
const CFStringRef kCFHTTPAuthenticationSchemeNegotiate = CFSTR("Negotiate");
const CFStringRef kCFHTTPAuthenticationUsername = CFSTR("kCFHTTPAuthenticationUsername");
const CFStringRef kCFHTTPAuthenticationPassword = CFSTR("kCFHTTPAuthenticationPassword");
const CFStringRef kCFHTTPAuthenticationAccountDomain = CFSTR("kCFHTTPAuthenticationAccountDomain");
const CFStringRef kCFGetAddrInfoFailureKey = CFSTR("kCFGetAddrInfoFailureKey");
const CFStringRef kCFStreamPropertyHTTPProxy = CFSTR("kCFStreamPropertyHTTPProxy");
const CFStringRef kCFStreamPropertyHTTPResponseHeader = CFSTR("kCFStreamPropertyHTTPResponseHeader");
const CFStringRef kCFStreamPropertyHTTPShouldAutoredirect = CFSTR("kCFStreamPropertyHTTPShouldAutoredirect");
const CFStringRef kCFStreamPropertyHTTPAttemptPersistentConnection = CFSTR("kCFStreamPropertyHTTPAttemptPersistentConnection");
const CFStringRef kCFStreamPropertySSLContext = CFSTR("kCFStreamPropertySSLContext");
const CFStringRef kCFStreamPropertySSLPeerTrust = CFSTR("kCFStreamPropertySSLPeerTrust");
const CFStringRef kCFStreamPropertySSLSettings = CFSTR("kCFStreamPropertySSLSettings");
const CFStringRef kCFStreamSSLCertificates = CFSTR("kCFStreamSSLCertificates");
const CFStringRef kCFStreamSSLPeerName = CFSTR("kCFStreamSSLPeerName");
const CFStringRef kCFStreamSSLValidatesCertificateChain = CFSTR("kCFStreamSSLValidatesCertificateChain");
const SInt32 kCFStreamErrorDomainHTTP = 4;


typedef CFMutableDictionaryRef CFHTTPMessageRef;

static const CFStringRef kRequest = CFSTR("request"), kMethod = CFSTR("method"), kURL = CFSTR("url"),
    kVersion = CFSTR("version"), kStatus = CFSTR("status"), kStatusLine = CFSTR("statusLine"), kHeaders = CFSTR("headers"),
    kBody = CFSTR("body"), kPending = CFSTR("pending"), kComplete = CFSTR("complete");

static CFMutableDictionaryRef newMessage(Boolean request)
{
    CFMutableDictionaryRef m = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFMutableDictionaryRef h = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(m, kRequest, request ? kCFBooleanTrue : kCFBooleanFalse);
    CFDictionarySetValue(m, kHeaders, h);
    CFRelease(h);
    return m;
}

CFHTTPMessageRef CFHTTPMessageCreateRequest(CFAllocatorRef alloc, CFStringRef requestMethod, CFURLRef url, CFStringRef httpVersion)
{
    CFMutableDictionaryRef m = newMessage(true);
    if (requestMethod)
        CFDictionarySetValue(m, kMethod, requestMethod);
    if (url)
        CFDictionarySetValue(m, kURL, url);
    CFDictionarySetValue(m, kVersion, httpVersion ? httpVersion : kCFHTTPVersion1_1);
    CFDictionarySetValue(m, kComplete, kCFBooleanTrue);
    return m;
}

CFHTTPMessageRef CFHTTPMessageCreateEmpty(CFAllocatorRef alloc, Boolean isRequest)
{
    return newMessage(isRequest);
}

// a header's stored name, compared without case, so a later set replaces it
static CFStringRef headerKey(CFDictionaryRef headers, CFStringRef field)
{
    CFIndex n = CFDictionaryGetCount(headers);
    CFStringRef found = NULL;
    if (n == 0 || field == NULL)
        return NULL;
    const void **keys = malloc(sizeof(void *) * n);
    CFDictionaryGetKeysAndValues(headers, keys, NULL);
    for (CFIndex i = 0; i < n && !found; i++)
        if (CFStringCompare(keys[i], field, kCFCompareCaseInsensitive) == kCFCompareEqualTo)
            found = keys[i];
    free(keys);
    return found;
}

void CFHTTPMessageSetHeaderFieldValue(CFHTTPMessageRef message, CFStringRef headerField, CFStringRef value)
{
    CFMutableDictionaryRef h = (CFMutableDictionaryRef)CFDictionaryGetValue(message, kHeaders);
    CFStringRef old = headerKey(h, headerField);
    if (old)
        CFDictionaryRemoveValue(h, old);
    if (value)
        CFDictionarySetValue(h, headerField, value);
}

CFStringRef CFHTTPMessageCopyHeaderFieldValue(CFHTTPMessageRef message, CFStringRef headerField)
{
    CFDictionaryRef h = CFDictionaryGetValue(message, kHeaders);
    CFStringRef key = headerKey(h, headerField);
    CFStringRef v = key ? CFDictionaryGetValue(h, key) : NULL;
    return v ? CFRetain(v) : NULL;
}

CFDictionaryRef CFHTTPMessageCopyAllHeaderFields(CFHTTPMessageRef message)
{
    return CFDictionaryCreateCopy(NULL, CFDictionaryGetValue(message, kHeaders));
}

void CFHTTPMessageSetBody(CFHTTPMessageRef message, CFDataRef bodyData)
{
    if (bodyData)
        CFDictionarySetValue(message, kBody, bodyData);
    else
        CFDictionaryRemoveValue(message, kBody);
}

CFStringRef CFHTTPMessageCopyRequestMethod(CFHTTPMessageRef request)
{
    CFStringRef v = CFDictionaryGetValue(request, kMethod);
    return v ? CFRetain(v) : NULL;
}

CFURLRef CFHTTPMessageCopyRequestURL(CFHTTPMessageRef request)
{
    CFURLRef v = CFDictionaryGetValue(request, kURL);
    return v ? CFRetain(v) : NULL;
}

CFStringRef CFHTTPMessageCopyVersion(CFHTTPMessageRef message)
{
    CFStringRef v = CFDictionaryGetValue(message, kVersion);
    return CFRetain(v ? v : kCFHTTPVersion1_1);
}

CFIndex CFHTTPMessageGetResponseStatusCode(CFHTTPMessageRef response)
{
    CFNumberRef n = CFDictionaryGetValue(response, kStatus);
    CFIndex code = 0;
    if (n)
        CFNumberGetValue(n, kCFNumberCFIndexType, &code);
    return code;
}

CFStringRef CFHTTPMessageCopyResponseStatusLine(CFHTTPMessageRef response)
{
    CFStringRef v = CFDictionaryGetValue(response, kStatusLine);
    return v ? CFRetain(v) : NULL;
}

Boolean CFHTTPMessageIsHeaderComplete(CFHTTPMessageRef message)
{
    return CFDictionaryGetValue(message, kComplete) == kCFBooleanTrue;
}

static CFStringRef lineString(const UInt8 *p, CFIndex n)
{
    if (n > 0 && p[n - 1] == '\r')
        n--;
    return CFStringCreateWithBytes(NULL, p, n, kCFStringEncodingISOLatin1, false);
}

// the start line, then a header per line up to the empty line, then everything after is body
static void parseHead(CFHTTPMessageRef m)
{
    CFMutableDataRef pending = (CFMutableDataRef)CFDictionaryGetValue(m, kPending);
    const UInt8 *p = CFDataGetBytePtr(pending), *end = p + CFDataGetLength(pending);
    Boolean first = CFDictionaryGetValue(m, kStatusLine) == NULL && CFDictionaryGetValue(m, kMethod) == NULL;
    while (p < end) {
        const UInt8 *nl = memchr(p, '\n', (size_t)(end - p));
        if (nl == NULL)
            break;
        CFStringRef line = lineString(p, nl - p);
        p = nl + 1;
        if (line == NULL)
            continue;
        if (CFStringGetLength(line) == 0) {
            CFRelease(line);
            CFDictionarySetValue(m, kComplete, kCFBooleanTrue);
            CFDataRef body = CFDataCreate(NULL, p, end - p);
            CFDictionarySetValue(m, kBody, body);
            CFRelease(body);
            p = end;
            break;
        }
        if (first) {
            first = false;
            CFArrayRef parts = CFStringCreateArrayBySeparatingStrings(NULL, line, CFSTR(" "));
            if (CFDictionaryGetValue(m, kRequest) == kCFBooleanTrue) {
                if (CFArrayGetCount(parts) >= 3) {
                    CFDictionarySetValue(m, kMethod, CFArrayGetValueAtIndex(parts, 0));
                    CFURLRef url = CFURLCreateWithString(NULL, CFArrayGetValueAtIndex(parts, 1), NULL);
                    if (url) {
                        CFDictionarySetValue(m, kURL, url);
                        CFRelease(url);
                    }
                    CFDictionarySetValue(m, kVersion, CFArrayGetValueAtIndex(parts, 2));
                }
            } else {
                CFDictionarySetValue(m, kStatusLine, line);
                if (CFArrayGetCount(parts) >= 2) {
                    CFDictionarySetValue(m, kVersion, CFArrayGetValueAtIndex(parts, 0));
                    CFIndex code = CFStringGetIntValue(CFArrayGetValueAtIndex(parts, 1));
                    CFNumberRef n = CFNumberCreate(NULL, kCFNumberCFIndexType, &code);
                    CFDictionarySetValue(m, kStatus, n);
                    CFRelease(n);
                }
            }
            CFRelease(parts);
        } else {
            CFRange colon = CFStringFind(line, CFSTR(":"), 0);
            if (colon.location != kCFNotFound) {
                CFStringRef name = CFStringCreateWithSubstring(NULL, line, CFRangeMake(0, colon.location));
                CFMutableStringRef value = CFStringCreateMutableCopy(NULL, 0, line);
                CFStringDelete(value, CFRangeMake(0, colon.location + 1));
                CFStringTrimWhitespace(value);
                CFHTTPMessageSetHeaderFieldValue(m, name, value);
                CFRelease(name);
                CFRelease(value);
            }
        }
        CFRelease(line);
    }
    CFDataRef rest = CFDataCreate(NULL, p, end - p);
    CFDataSetLength(pending, 0);
    CFDataAppendBytes(pending, CFDataGetBytePtr(rest), CFDataGetLength(rest));
    CFRelease(rest);
}

Boolean CFHTTPMessageAppendBytes(CFHTTPMessageRef message, const UInt8 *newBytes, CFIndex numBytes)
{
    if (CFHTTPMessageIsHeaderComplete(message)) {
        CFMutableDataRef body = CFDataCreateMutable(NULL, 0);
        CFDataRef old = CFDictionaryGetValue(message, kBody);
        if (old)
            CFDataAppendBytes(body, CFDataGetBytePtr(old), CFDataGetLength(old));
        CFDataAppendBytes(body, newBytes, numBytes);
        CFDictionarySetValue(message, kBody, body);
        CFRelease(body);
        return true;
    }
    CFMutableDataRef pending = (CFMutableDataRef)CFDictionaryGetValue(message, kPending);
    if (pending == NULL) {
        pending = CFDataCreateMutable(NULL, 0);
        CFDictionarySetValue(message, kPending, pending);
        CFRelease(pending);
    }
    CFDataAppendBytes(pending, newBytes, numBytes);
    parseHead(message);
    return true;
}

static void appendString(CFMutableDataRef d, CFStringRef s)
{
    CFIndex used = 0, len = CFStringGetLength(s);
    CFStringGetBytes(s, CFRangeMake(0, len), kCFStringEncodingUTF8, '?', false, NULL, 0, &used);
    UInt8 *buf = malloc((size_t)used + 1);
    CFStringGetBytes(s, CFRangeMake(0, len), kCFStringEncodingUTF8, '?', false, buf, used, &used);
    CFDataAppendBytes(d, buf, used);
    free(buf);
}

CFDataRef CFHTTPMessageCopySerializedMessage(CFHTTPMessageRef message)
{
    CFMutableDataRef d = CFDataCreateMutable(NULL, 0);
    CFStringRef version = CFDictionaryGetValue(message, kVersion);
    CFStringRef start;
    if (CFDictionaryGetValue(message, kRequest) == kCFBooleanTrue) {
        CFURLRef url = CFDictionaryGetValue(message, kURL);
        CFStringRef path = url ? CFURLCopyPath(url) : NULL;
        CFStringRef query = url ? CFURLCopyQueryString(url, NULL) : NULL;
        start = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ %@%s%@ %@\r\n"), CFDictionaryGetValue(message, kMethod),
                                         path && CFStringGetLength(path) ? path : CFSTR("/"), query ? "?" : "", query ? query : CFSTR(""),
                                         version ? version : kCFHTTPVersion1_1);
        if (path)
            CFRelease(path);
        if (query)
            CFRelease(query);
    } else {
        CFStringRef line = CFDictionaryGetValue(message, kStatusLine);
        start = line ? CFStringCreateWithFormat(NULL, NULL, CFSTR("%@\r\n"), line)
                     : CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ %ld\r\n"), version ? version : kCFHTTPVersion1_1,
                                                (long)CFHTTPMessageGetResponseStatusCode(message));
    }
    appendString(d, start);
    CFRelease(start);
    CFDictionaryRef h = CFDictionaryGetValue(message, kHeaders);
    CFIndex n = CFDictionaryGetCount(h);
    const void **keys = malloc(sizeof(void *) * (n + 1)), **values = malloc(sizeof(void *) * (n + 1));
    CFDictionaryGetKeysAndValues(h, keys, values);
    for (CFIndex i = 0; i < n; i++) {
        CFStringRef line = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@: %@\r\n"), keys[i], values[i]);
        appendString(d, line);
        CFRelease(line);
    }
    free(keys);
    free(values);
    CFDataAppendBytes(d, (const UInt8 *)"\r\n", 2);
    CFDataRef body = CFDictionaryGetValue(message, kBody);
    if (body)
        CFDataAppendBytes(d, CFDataGetBytePtr(body), CFDataGetLength(body));
    return d;
}

// authentication: the scheme from the response's challenge, credentials applied as a Basic Authorization header
typedef CFMutableDictionaryRef CFHTTPAuthenticationRef;
static const CFStringRef kScheme = CFSTR("scheme");

CFHTTPAuthenticationRef CFHTTPAuthenticationCreateFromResponse(CFAllocatorRef alloc, CFHTTPMessageRef response)
{
    CFMutableDictionaryRef a = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef challenge = CFHTTPMessageCopyHeaderFieldValue(response, CFSTR("WWW-Authenticate"));
    if (challenge == NULL)
        challenge = CFHTTPMessageCopyHeaderFieldValue(response, CFSTR("Proxy-Authenticate"));
    if (challenge) {
        CFRange sp = CFStringFind(challenge, CFSTR(" "), 0);
        CFStringRef scheme = CFStringCreateWithSubstring(NULL, challenge,
                                                         CFRangeMake(0, sp.location == kCFNotFound ? CFStringGetLength(challenge) : sp.location));
        CFDictionarySetValue(a, kScheme, scheme);
        CFRelease(scheme);
        CFRelease(challenge);
    }
    return a;
}

Boolean CFHTTPAuthenticationIsValid(CFHTTPAuthenticationRef auth, void *error)
{
    CFStringRef scheme = CFDictionaryGetValue(auth, kScheme);
    if (error)
        memset(error, 0, 16);
    return scheme && CFStringCompare(scheme, kCFHTTPAuthenticationSchemeBasic, kCFCompareCaseInsensitive) == kCFCompareEqualTo;
}

CFStringRef CFHTTPAuthenticationCopyMethod(CFHTTPAuthenticationRef auth)
{
    CFStringRef scheme = CFDictionaryGetValue(auth, kScheme);
    return scheme ? CFRetain(scheme) : NULL;
}

Boolean CFHTTPAuthenticationRequiresUserNameAndPassword(CFHTTPAuthenticationRef auth)
{
    return true;
}

Boolean CFHTTPAuthenticationRequiresAccountDomain(CFHTTPAuthenticationRef auth)
{
    return false;
}

static CFStringRef base64(CFDataRef data)
{
    static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const UInt8 *p = CFDataGetBytePtr(data);
    CFIndex n = CFDataGetLength(data), o = 0;
    char *out = malloc((size_t)(n + 2) / 3 * 4 + 1);
    for (CFIndex i = 0; i < n; i += 3) {
        UInt32 v = (UInt32)p[i] << 16 | (i + 1 < n ? (UInt32)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        out[o++] = tab[v >> 18 & 63];
        out[o++] = tab[v >> 12 & 63];
        out[o++] = i + 1 < n ? tab[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? tab[v & 63] : '=';
    }
    out[o] = 0;
    CFStringRef s = CFStringCreateWithCString(NULL, out, kCFStringEncodingASCII);
    free(out);
    return s;
}

Boolean CFHTTPMessageApplyCredentialDictionary(CFHTTPMessageRef request, CFHTTPAuthenticationRef auth, CFDictionaryRef dict, void *error)
{
    if (error)
        memset(error, 0, 16);
    if (!CFHTTPAuthenticationIsValid(auth, NULL) || dict == NULL)
        return false;
    CFStringRef user = CFDictionaryGetValue(dict, kCFHTTPAuthenticationUsername);
    CFStringRef pass = CFDictionaryGetValue(dict, kCFHTTPAuthenticationPassword);
    CFStringRef pair = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@:%@"), user ? user : CFSTR(""), pass ? pass : CFSTR(""));
    CFDataRef bytes = CFStringCreateExternalRepresentation(NULL, pair, kCFStringEncodingUTF8, 0);
    CFStringRef enc = base64(bytes);
    CFStringRef value = CFStringCreateWithFormat(NULL, NULL, CFSTR("Basic %@"), enc);
    CFHTTPMessageSetHeaderFieldValue(request, CFSTR("Authorization"), value);
    CFRelease(value);
    CFRelease(enc);
    CFRelease(bytes);
    CFRelease(pair);
    return true;
}

// Basic is the only scheme that needs no challenge from the server first
Boolean CFHTTPMessageAddAuthentication(CFHTTPMessageRef request, CFHTTPMessageRef response, CFStringRef user, CFStringRef pass,
                                       CFStringRef scheme, Boolean forProxy)
{
    if (request == NULL || user == NULL || pass == NULL ||
        (scheme && CFStringCompare(scheme, kCFHTTPAuthenticationSchemeBasic, kCFCompareCaseInsensitive) != kCFCompareEqualTo))
        return false;
    CFStringRef pair = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@:%@"), user, pass);
    CFDataRef bytes = CFStringCreateExternalRepresentation(NULL, pair, kCFStringEncodingUTF8, 0);
    CFStringRef enc = base64(bytes);
    CFStringRef value = CFStringCreateWithFormat(NULL, NULL, CFSTR("Basic %@"), enc);
    CFHTTPMessageSetHeaderFieldValue(request, forProxy ? CFSTR("Proxy-Authorization") : CFSTR("Authorization"), value);
    CFRelease(value);
    CFRelease(enc);
    CFRelease(bytes);
    CFRelease(pair);
    return true;
}

// there is no HTTP or FTP stream yet, NULL is the documented answer for one that could not be made
CFReadStreamRef CFReadStreamCreateForHTTPRequest(CFAllocatorRef allocator, CFHTTPMessageRef request) { return NULL; }
CFReadStreamRef CFReadStreamCreateWithFTPURL(CFAllocatorRef allocator, CFURLRef url) { return NULL; }
const CFStringRef kCFStreamPropertyFTPUserName = CFSTR("kCFStreamPropertyFTPUserName");
const CFStringRef kCFStreamPropertyFTPPassword = CFSTR("kCFStreamPropertyFTPPassword");
const CFStringRef kCFStreamPropertyFTPUsePassiveMode = CFSTR("kCFStreamPropertyFTPUsePassiveMode");
const CFStringRef kCFStreamPropertyFTPResourceSize = CFSTR("kCFStreamPropertyFTPResourceSize");
const CFStringRef kCFStreamPropertyFTPFetchResourceInfo = CFSTR("kCFStreamPropertyFTPFetchResourceInfo");
const CFStringRef kCFStreamPropertyFTPFileTransferOffset = CFSTR("kCFStreamPropertyFTPFileTransferOffset");
const CFStringRef kCFStreamPropertyFTPAttemptPersistentConnection = CFSTR("kCFStreamPropertyFTPAttemptPersistentConnection");
const CFStringRef kCFStreamPropertyFTPProxy = CFSTR("kCFStreamPropertyFTPProxy");

// a host is its name and, once resolved, its addresses as sockaddr data
typedef CFMutableDictionaryRef CFHostRef;
typedef struct {
    CFIndex version;
    void *info;
    const void *(*retain)(const void *);
    void (*release)(const void *);
    CFStringRef (*copyDescription)(const void *);
} CFHostClientContext;
typedef void (*CFHostClientCallBack)(CFHostRef theHost, int typeInfo, const void *error, void *info);
static const CFStringRef kName = CFSTR("name"), kAddresses = CFSTR("addresses");

CFHostRef CFHostCreateWithName(CFAllocatorRef allocator, CFStringRef hostname)
{
    CFMutableDictionaryRef h = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (hostname)
        CFDictionarySetValue(h, kName, hostname);
    return h;
}

// addresses only (typeInfo 0), the client, if any, is called before this returns
Boolean CFHostStartInfoResolution(CFHostRef theHost, int info, CFStreamError *error)
{
    char name[1024];
    struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *res = NULL;
    CFStringRef hostname = CFDictionaryGetValue(theHost, kName);
    if (error)
        *error = (CFStreamError){ 0, 0 };
    if (info != 0 || hostname == NULL || !CFStringGetCString(hostname, name, sizeof(name), kCFStringEncodingUTF8))
        return false;
    int rc = getaddrinfo(name, NULL, &hints, &res);
    if (rc != 0) {
        if (error)
            *error = (CFStreamError){ 12, rc }; // kCFStreamErrorDomainNetDB
        return false;
    }
    CFMutableArrayRef list = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        CFDataRef d = CFDataCreate(NULL, (const UInt8 *)a->ai_addr, a->ai_addrlen);
        CFArrayAppendValue(list, d);
        CFRelease(d);
    }
    freeaddrinfo(res);
    CFDictionarySetValue(theHost, kAddresses, list);
    CFRelease(list);
    CFDataRef cb = CFDictionaryGetValue(theHost, CFSTR("client"));
    if (cb) {
        const struct { CFHostClientCallBack fn; void *info; } *c = (const void *)CFDataGetBytePtr(cb);
        CFStreamError noError = { 0, 0 };
        c->fn(theHost, 0, &noError, c->info);
    }
    return true;
}

CFArrayRef CFHostGetAddressing(CFHostRef theHost, Boolean *hasBeenResolved)
{
    CFArrayRef list = CFDictionaryGetValue(theHost, kAddresses);
    if (hasBeenResolved)
        *hasBeenResolved = list != NULL;
    return list;
}

Boolean CFHostSetClient(CFHostRef theHost, CFHostClientCallBack clientCB, CFHostClientContext *clientContext)
{
    if (clientCB == NULL) {
        CFDictionaryRemoveValue(theHost, CFSTR("client"));
        return true;
    }
    struct { CFHostClientCallBack fn; void *info; } c = { clientCB, clientContext ? clientContext->info : NULL };
    CFDataRef d = CFDataCreate(NULL, (const UInt8 *)&c, sizeof(c));
    CFDictionarySetValue(theHost, CFSTR("client"), d);
    CFRelease(d);
    return true;
}

// resolution is synchronous, so there is nothing to schedule or cancel
void CFHostScheduleWithRunLoop(CFHostRef theHost, CFRunLoopRef runLoop, CFStringRef runLoopMode) { }
void CFHostUnscheduleFromRunLoop(CFHostRef theHost, CFRunLoopRef runLoop, CFStringRef runLoopMode) { }
void CFHostCancelInfoResolution(CFHostRef theHost, int info) { }

void CFStreamCreatePairWithSocketToCFHost(CFAllocatorRef alloc, CFHostRef host, SInt32 port, CFReadStreamRef *readStream,
                                          CFWriteStreamRef *writeStream)
{
    CFStringRef name = CFDictionaryGetValue(host, kName);
    if (name == NULL) {
        if (readStream)
            *readStream = NULL;
        if (writeStream)
            *writeStream = NULL;
        return;
    }
    CFStreamCreatePairWithSocketToHost(alloc, name, (UInt32)port, readStream, writeStream);
}
