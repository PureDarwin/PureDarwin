#include <CoreFoundation/CFRuntime.h>
#include <Security/Security.h>
#include <Security/SecTask.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* SecImportExport.h declares these only under SEC_OS_OSX, and the sec core is
 * built as the iOS flavour, so they are absent there - but SecItemExport still
 * needs a signature. */
#if !defined(SEC_OS_OSX) || !SEC_OS_OSX
typedef uint32_t SecExternalFormat;
typedef uint32_t SecItemImportExportFlags;
#endif

static CFDictionaryRef copyProcessRight(const char *rightName);
static Boolean rightAlwaysAllowed(CFDictionaryRef definition);
static AuthorizationRights *copyItemSet(const AuthorizationRights *rights);

static CFTypeID keychainItemTypeID;
static const CFRuntimeClass keychainItemClass = { .className = "SecKeychainItem" };

static void registerKeychainItem(void)
{
    keychainItemTypeID = _CFRuntimeRegisterClass(&keychainItemClass);
}

CFTypeID SecKeychainItemGetTypeID(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, registerKeychainItem);
    return keychainItemTypeID;
}

/*
 * Authorization.
 *
 * Threat model. PureDarwin has no kernel-enforced code signing: a process cannot prove which program it is, any
 * process of a user can be any of that user's programs with code injected, and a root service cannot trust a
 * client for who it is. So a right is never granted for who the caller is (other than root asking for itself),
 * and never for a flag a caller wrote into an external form. It is granted when an administrator typed their
 * password for it, and that is recorded in one place, pdauthd (src/Userspace/Argon/loginwindow/pdauthd.c), a root
 * daemon that knows each requester from the kernel's audit token on its socket.
 *
 *  - An AuthorizationRef holds pdauthd's random 32-byte handle. Its external form is that handle and nothing
 *    else, so a forged form names no record and a copied one is only good to its first redeemer (pdauthd).
 *  - AuthorizationCopyRights grants a right when
 *      the process is root (real and effective uid 0) and the reference is its own, not one made from an
 *        external form: root asking for itself gains nothing it does not have;
 *      or this process defined the right as "allow" and the reference is its own: that answers only the
 *        process's own question;
 *      or pdauthd says an administrator granted the right on this handle with their password.
 *    Otherwise, for a reference of its own with kAuthorizationFlagExtendRights and interaction allowed, it
 *    asks pdauthd to authorize: pdauthd starts SecurityAgent itself, shows the requesting program's path (from
 *    the audit token) and every right it will grant, reads the name and password from the dialog, checks them
 *    against dslocal and the admin group and records the grant. This process never sees the password; it gets
 *    ok, denied or cancelled (errAuthorizationCanceled). Only a process that is already root may pass the
 *    environment items "username" and "password" instead, for tools without a screen. A reference made from an external form never prompts and never uses
 *    local rules: a root service only ever learns what pdauthd says about the handle it was given.
 *  - A root XPC service (launchd/pd_role_root.c) is trusted for its code only. It must check every privileged
 *    request with AuthorizationCreateFromExternalForm and AuthorizationCopyRights, which come here.
 */
#include <sys/socket.h>
#include <sys/un.h>
#include <stdint.h>
#include <fcntl.h>
#include <sys/time.h>

#define PDAUTH_SOCKET "/var/run/pdauthd.sock"

struct AuthorizationOpaqueRef {
    uint8_t handle[kAuthorizationExternalFormLength];
    Boolean hasHandle;
    Boolean external;
};

static void wipe(void *p, size_t len)
{
    volatile uint8_t *v = p;
    while ( len-- )  *v++ = 0;
}

typedef struct { const char *key; const void *value; size_t len; } authdItem;

static int authdWriteAll(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while ( len > 0 ) {
        ssize_t n = write(fd, p, len);
        if ( n < 0 && errno == EINTR )  continue;
        if ( n <= 0 )  return -1;
        p += n;
        len -= (size_t) n;
    }
    return 0;
}

static int authdReadAll(int fd, void *buf, size_t len)
{
    char *p = buf;
    while ( len > 0 ) {
        ssize_t n = read(fd, p, len);
        if ( n < 0 && errno == EINTR )  continue;
        if ( n <= 0 )  return -1;
        p += n;
        len -= (size_t) n;
    }
    return 0;
}

static int authdWriteChunk(int fd, const void *bytes, size_t len)
{
    uint32_t n = (uint32_t) len;
    return authdWriteAll(fd, &n, sizeof(n)) == 0 && authdWriteAll(fd, bytes, len) == 0 ? 0 : -1;
}

/* One request to pdauthd. True when it answered "ok". Its status word lands in status, the handle the reply
 * carries, if any, in handle. seconds bounds the wait: a request that shows the dialog takes minutes. */
static Boolean authdCallStatus(const authdItem *items, int count, uint8_t *handle, char *status, size_t statusLen,
                               int seconds)
{
    struct sockaddr_un sun = { .sun_family = AF_UNIX };
    struct timeval tv = { seconds, 0 };
    Boolean ok = false, gotHandle = false;
    uint32_t n;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if ( fd < 0 )  return false;
    (void) fcntl(fd, F_SETFD, FD_CLOEXEC);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    strlcpy(sun.sun_path, PDAUTH_SOCKET, sizeof(sun.sun_path));
    if ( connect(fd, (struct sockaddr *) &sun, sizeof(sun)) != 0 )  goto out;
    n = (uint32_t) count;
    if ( authdWriteAll(fd, &n, sizeof(n)) != 0 )  goto out;
    for ( int i = 0; i < count; i++ ) {
        size_t len = items[i].len ? items[i].len : strlen(items[i].value);
        if ( authdWriteChunk(fd, items[i].key, strlen(items[i].key)) != 0 ||
             authdWriteChunk(fd, items[i].value, len) != 0 )  goto out;
    }
    if ( authdReadAll(fd, &n, sizeof(n)) != 0 || n > 16 )  goto out;
    for ( uint32_t i = 0; i < n; i++ ) {
        char key[16], value[512];
        uint32_t klen, vlen;
        if ( authdReadAll(fd, &klen, sizeof(klen)) != 0 || klen >= sizeof(key) ||
             authdReadAll(fd, key, klen) != 0 )  goto out;
        key[klen] = '\0';
        if ( authdReadAll(fd, &vlen, sizeof(vlen)) != 0 || vlen >= sizeof(value) ||
             authdReadAll(fd, value, vlen) != 0 )  goto out;
        value[vlen] = '\0';
        if ( strcmp(key, "status") == 0 ) {
            ok = strcmp(value, "ok") == 0;
            if ( status )  strlcpy(status, value, statusLen);
        }
        if ( strcmp(key, "handle") == 0 && vlen == kAuthorizationExternalFormLength && handle ) {
            memcpy(handle, value, vlen);
            gotHandle = true;
        }
    }
    if ( handle && !gotHandle )  ok = false;
out:
    close(fd);
    return ok;
}

static Boolean authdCall(const authdItem *items, int count, uint8_t *handle)
{
    return authdCallStatus(items, count, handle, NULL, 0, 30);
}

static Boolean authdCheck(const struct AuthorizationOpaqueRef *ref, const char *right)
{
    authdItem items[] = {
        { "op", "check", 0 },
        { "handle", ref->handle, sizeof(ref->handle) },
        { "right", right, 0 },
    };
    return ref->hasHandle && right && right[0] && authdCall(items, 3, NULL);
}

static Boolean hasEnvironmentItem(const AuthorizationEnvironment *environment, const char *name)
{
    for ( UInt32 i = 0; environment && i < environment->count; i++ )
        if ( environment->items[i].name && strcmp(environment->items[i].name, name) == 0 )  return true;
    return false;
}

static const char *environmentString(const AuthorizationEnvironment *environment, const char *name,
                                     char *buf, size_t len)
{
    for ( UInt32 i = 0; environment && i < environment->count; i++ ) {
        const AuthorizationItem *item = &environment->items[i];
        if ( item->name && strcmp(item->name, name) == 0 && item->value && item->valueLength < len ) {
            memcpy(buf, item->value, item->valueLength);
            buf[item->valueLength] = '\0';
            return buf;
        }
    }
    return NULL;
}

/* Asks pdauthd to record the rights still missing on this handle. pdauthd shows the dialog itself and reads the
 * password from it; this process never sees it and learns only ok, denied or cancelled. The environment items
 * "username" and "password" are passed on only by a process that is root already, for tools without a screen;
 * pdauthd refuses them from anyone else. */
static OSStatus authdAuthorize(struct AuthorizationOpaqueRef *ref, const char **pending, UInt32 npending,
                               const AuthorizationEnvironment *environment, AuthorizationFlags flags)
{
    static const char *const display[] = { "DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "XAUTHORITY", "PD_X11" };
    char ebuf1[256], ebuf2[512], keys[5][32], status[32] = "";
    Boolean root = getuid() == 0 && geteuid() == 0;
    const char *envUser = root ? environmentString(environment, "username", ebuf1, sizeof(ebuf1)) : NULL;
    const char *envPassword = root ? environmentString(environment, "password", ebuf2, sizeof(ebuf2)) : NULL;
    authdItem items[4 + 16 + 5];
    int count = 0;

    if ( npending > 16 )  return errAuthorizationDenied;
    items[count++] = (authdItem) { "op", "authorize", 0 };
    items[count++] = (authdItem) { "handle", ref->handle, sizeof(ref->handle) };
    for ( UInt32 i = 0; i < npending; i++ )  items[count++] = (authdItem) { "right", pending[i], 0 };
    if ( envUser && envPassword ) {
        items[count++] = (authdItem) { "user", envUser, 0 };
        items[count++] = (authdItem) { "password", envPassword, 0 };
    } else if ( flags & kAuthorizationFlagInteractionAllowed ) {
        // where the dialog should appear: this process's session, pdauthd checks the values
        for ( size_t i = 0; i < sizeof(display) / sizeof(display[0]); i++ ) {
            const char *v = getenv(display[i]);
            if ( v == NULL || v[0] == '\0' )  continue;
            snprintf(keys[i], sizeof(keys[i]), "env.%s", display[i]);
            items[count++] = (authdItem) { keys[i], v, 0 };
        }
    } else {
        return errAuthorizationInteractionNotAllowed;
    }
    Boolean ok = authdCallStatus(items, count, NULL, status, sizeof(status), 900);
    wipe(ebuf2, sizeof(ebuf2));
    if ( ok )  return errAuthorizationSuccess;
    return strcmp(status, "cancelled") == 0 ? errAuthorizationCanceled : errAuthorizationDenied;
}

static struct AuthorizationOpaqueRef *newReference(void)
{
    struct AuthorizationOpaqueRef *ref = calloc(1, sizeof(*ref));
    authdItem items[] = { { "op", "create", 0 } };

    // without pdauthd a reference can still hold root's and the process's own rights, never an administrator's
    if ( ref )  ref->hasHandle = authdCall(items, 1, ref->handle);
    return ref;
}

OSStatus
AuthorizationCreate(const AuthorizationRights *rights,
                    const AuthorizationEnvironment *environment,
                    AuthorizationFlags flags, AuthorizationRef *authorization)
{
    struct AuthorizationOpaqueRef *ref = newReference();
    OSStatus status = errAuthorizationSuccess;

    if ( ref == NULL )  return errAuthorizationInternal;
    if ( rights && rights->count )  status = AuthorizationCopyRights(ref, rights, environment, flags, NULL);
    if ( authorization ) {
        *authorization = ref;
    } else {
        AuthorizationFree(ref, kAuthorizationFlagDestroyRights);
    }
    return status;
}

OSStatus
AuthorizationFree(AuthorizationRef authorization, AuthorizationFlags flags)
{
    if ( authorization == NULL )  return errAuthorizationInvalidRef;
    if ( ( flags & kAuthorizationFlagDestroyRights ) && authorization->hasHandle && !authorization->external ) {
        authdItem items[] = { { "op", "free", 0 }, { "handle", authorization->handle, sizeof(authorization->handle) } };
        (void) authdCall(items, 2, NULL);
    }
    free((void *) authorization);
    return errAuthorizationSuccess;
}

OSStatus
AuthorizationCopyRights(AuthorizationRef authorization,
                        const AuthorizationRights *rights,
                        const AuthorizationEnvironment *environment,
                        AuthorizationFlags flags,
                        AuthorizationRights **authorizedRights)
{
    struct AuthorizationOpaqueRef *ref = (struct AuthorizationOpaqueRef *) authorization;
    const char *pending[16];
    UInt32 npending = 0;

    if ( authorizedRights )  *authorizedRights = NULL;
    // PD_AUTH_TRACE=1 shows what a caller asks for, to see how an app uses Authorization from the outside
    if ( getenv("PD_AUTH_TRACE") ) {
        fprintf(stderr, "Authorization: CopyRights ref %p external %d handle %d flags 0x%x env %u rights", (void *) ref,
                ref ? ref->external : -1, ref ? ref->hasHandle : -1, (unsigned) flags,
                environment ? (unsigned) environment->count : 0);
        for ( UInt32 i = 0; rights && i < rights->count; i++ )  fprintf(stderr, " %s", rights->items[i].name);
        fprintf(stderr, "\n");
    }
    if ( ref == NULL )  return errAuthorizationInvalidRef;
    if ( rights == NULL || rights->count == 0 )  return errAuthorizationSuccess;
    // pdauthd may have started after the reference was made, at login or in a fresh session
    if ( !ref->hasHandle && !ref->external ) {
        authdItem create[] = { { "op", "create", 0 } };
        ref->hasHandle = authdCall(create, 1, ref->handle);
    }
    // root asking for itself holds every right. When it names an administrator and password in the environment
    // it wants more than that: the grant recorded with pdauthd, so the reference's external form carries it
    // to a root service. Then pdauthd decides, as for anyone.
    Boolean recorded = getuid() == 0 && geteuid() == 0 && hasEnvironmentItem(environment, "username");
    Boolean root = getuid() == 0 && geteuid() == 0 && !ref->external && !recorded;
    for ( UInt32 i = 0; i < rights->count; i++ ) {
        const char *name = rights->items[i].name;
        if ( name == NULL || name[0] == '\0' || strlen(name) >= 128 )  return errAuthorizationInvalidSet;
        // a right is shown to a person: printable ASCII only, so no newline can fake the dialog's text
        for ( const char *c = name; *c; c++ )
            if ( (unsigned char) *c < 0x20 || (unsigned char) *c > 0x7e )  return errAuthorizationInvalidSet;
        if ( root )  continue;
        if ( !ref->external ) {
            CFDictionaryRef definition = copyProcessRight(name);
            Boolean allowed = definition && rightAlwaysAllowed(definition);
            if ( definition )  CFRelease(definition);
            if ( allowed )  continue;
        }
        if ( authdCheck(ref, name) )  continue;
        if ( npending == 16 )  return errAuthorizationDenied;
        pending[npending++] = name;
    }
    if ( npending ) {
        if ( ref->external || !ref->hasHandle || !( flags & kAuthorizationFlagExtendRights ) )
            return errAuthorizationDenied;
        OSStatus status = authdAuthorize(ref, pending, npending, environment, flags);
        if ( status != errAuthorizationSuccess )  return status;
        for ( UInt32 i = 0; i < npending; i++ )
            if ( !authdCheck(ref, pending[i]) )  return errAuthorizationDenied;
    }
    // the rights granted are the ones asked for, all of them, or the call failed above
    if ( authorizedRights ) {
        *authorizedRights = copyItemSet(rights);
        if ( *authorizedRights == NULL )  return errAuthorizationInternal;
    }
    return errAuthorizationSuccess;
}

/* Rights a process defines. A right a process sets with AuthorizationRightSet lives in a table of that process
 * only, so a set can never loosen what another process is allowed. A right defined there with the rule "allow"
 * is granted to that process's own authorizations, never to one made from an external form: what another
 * process hands over is judged by pdauthd alone. */
static pthread_mutex_t rightsLock = PTHREAD_MUTEX_INITIALIZER;
static CFMutableDictionaryRef processRights;

static CFStringRef copyRightName(const char *rightName)
{
    return rightName ? CFStringCreateWithCString(kCFAllocatorDefault, rightName, kCFStringEncodingUTF8) : NULL;
}

static CFDictionaryRef copyProcessRight(const char *rightName)
{
    CFStringRef name = copyRightName(rightName);
    CFDictionaryRef definition = NULL;

    if ( name == NULL )  return NULL;
    pthread_mutex_lock(&rightsLock);
    if ( processRights )  definition = CFDictionaryGetValue(processRights, name);
    if ( definition )  CFRetain(definition);
    pthread_mutex_unlock(&rightsLock);
    CFRelease(name);
    return definition;
}


// a definition is always granted when its rule, or its class, is allow
static Boolean rightAlwaysAllowed(CFDictionaryRef definition)
{
    CFStringRef allow = CFSTR("allow");
    CFTypeRef rule = CFDictionaryGetValue(definition, CFSTR("rule"));
    CFTypeRef ruleClass = CFDictionaryGetValue(definition, CFSTR("class"));

    if ( rule && CFGetTypeID(rule) == CFStringGetTypeID() && CFEqual(rule, allow) )  return true;
    if ( rule && CFGetTypeID(rule) == CFArrayGetTypeID() && CFArrayGetCount(rule) == 1 &&
         CFEqual(CFArrayGetValueAtIndex(rule, 0), allow) )  return true;
    return ruleClass && CFGetTypeID(ruleClass) == CFStringGetTypeID() && CFEqual(ruleClass, allow);
}

OSStatus AuthorizationRightGet(const char *rightName, CFDictionaryRef *rightDefinition);
OSStatus AuthorizationRightSet(AuthorizationRef authRef, const char *rightName, CFTypeRef rightDefinition,
                               CFStringRef descriptionKey, CFBundleRef bundle, CFStringRef localeTableName);

OSStatus
AuthorizationRightGet(const char *rightName, CFDictionaryRef *rightDefinition)
{
    CFDictionaryRef definition;

    if ( rightDefinition )  *rightDefinition = NULL;
    if ( rightName == NULL )  return errAuthorizationInvalidPointer;
    definition = copyProcessRight(rightName);
    if ( definition == NULL )  return errAuthorizationDenied;
    if ( rightDefinition )  *rightDefinition = definition;
    else  CFRelease(definition);
    return errAuthorizationSuccess;
}

OSStatus
AuthorizationRightSet(AuthorizationRef authRef, const char *rightName, CFTypeRef rightDefinition,
                      CFStringRef descriptionKey, CFBundleRef bundle, CFStringRef localeTableName)
{
    CFMutableDictionaryRef definition;
    CFStringRef name;

    (void) descriptionKey;
    (void) bundle;
    (void) localeTableName;
    if ( authRef == NULL )  return errAuthorizationInvalidRef;
    if ( rightName == NULL || rightDefinition == NULL )  return errAuthorizationInvalidPointer;
    // the definition is a dictionary, or the name of a rule to use as the right's rule
    definition = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                           &kCFTypeDictionaryValueCallBacks);
    if ( CFGetTypeID(rightDefinition) == CFDictionaryGetTypeID() ) {
        CFRelease(definition);
        definition = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, rightDefinition);
    } else if ( CFGetTypeID(rightDefinition) == CFStringGetTypeID() ) {
        CFDictionarySetValue(definition, CFSTR("class"), CFSTR("rule"));
        CFDictionarySetValue(definition, CFSTR("rule"), rightDefinition);
    } else {
        CFRelease(definition);
        return errAuthorizationInvalidSet;
    }
    name = copyRightName(rightName);
    pthread_mutex_lock(&rightsLock);
    if ( processRights == NULL )
        processRights = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(processRights, name, definition);
    pthread_mutex_unlock(&rightsLock);
    CFRelease(name);
    CFRelease(definition);
    return errAuthorizationSuccess;
}

OSStatus
AuthorizationMakeExternalForm(AuthorizationRef authorization,
                              AuthorizationExternalForm *extForm)
{
    if ( authorization == NULL )  return errAuthorizationInvalidRef;
    if ( extForm == NULL )  return errAuthorizationInvalidPointer;
    // the external form is pdauthd's handle and nothing else: it grants only what pdauthd recorded for it
    if ( !authorization->hasHandle )  return errAuthorizationExternalizeNotAllowed;
    memcpy(extForm->bytes, authorization->handle, kAuthorizationExternalFormLength);
    return errAuthorizationSuccess;
}

OSStatus
AuthorizationCreateFromExternalForm(const AuthorizationExternalForm *extForm,
                                    AuthorizationRef *authorization)
{
    struct AuthorizationOpaqueRef *ref;
    static const char zero[kAuthorizationExternalFormLength];

    if ( extForm == NULL || authorization == NULL )  return errAuthorizationInvalidPointer;
    if ( memcmp(extForm->bytes, zero, sizeof(zero)) == 0 )  return errAuthorizationInternalizeNotAllowed;
    ref = calloc(1, sizeof(*ref));
    if ( ref == NULL )  return errAuthorizationInternal;
    memcpy(ref->handle, extForm->bytes, kAuthorizationExternalFormLength);
    ref->hasHandle = true;
    ref->external = true;
    *authorization = ref;
    return errAuthorizationSuccess;
}

OSStatus
SecKeychainGetUserInteractionAllowed(Boolean *state)
{
    if ( state )  *state = false;
    return errSecSuccess;
}

OSStatus
SecKeychainSetUserInteractionAllowed(Boolean state)
{
    (void) state;
    return errSecSuccess;
}

OSStatus
SecKeychainSearchCopyNext(SecKeychainSearchRef searchRef,
                          SecKeychainItemRef *itemRef)
{
    (void) searchRef;
    if ( itemRef )  *itemRef = NULL;
    return errSecItemNotFound;
}

OSStatus
SecKeychainSearchCreateFromAttributes(CFTypeRef keychainOrArray,
                                      SecItemClass itemClass,
                                      const SecKeychainAttributeList *attrList,
                                      SecKeychainSearchRef *searchRef)
{
    (void) keychainOrArray;
    (void) itemClass;
    (void) attrList;
    if ( searchRef )  *searchRef = NULL;
    return errSecItemNotFound;
}

// the system domain is the root store trustd anchors on, user and admin domains hold nothing
OSStatus
SecTrustSettingsCopyCertificates(SecTrustSettingsDomain domain,
                                 CFArrayRef *certArray)
{
    static const char table_path[] = "/System/Library/Security/Certificates.bundle/Contents/Resources/certsTable.data";
    CFMutableArrayRef certs;
    uint8_t *table;
    size_t size, pos;
    FILE *file;

    if ( certArray )  *certArray = NULL;
    if (domain != kSecTrustSettingsDomainSystem)
        return errSecNoTrustSettings;
    if ((file = fopen(table_path, "rb")) == NULL)
        return errSecNoTrustSettings;
    fseek(file, 0, SEEK_END);
    size = (size_t)ftell(file);
    rewind(file);
    table = malloc(size);
    if (table == NULL || fread(table, 1, size, file) != size) {
        free(table);
        fclose(file);
        return errSecIO;
    }
    fclose(file);

    // each record is a uint32 record length, a uint32 DER length and the DER
    certs = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    for (pos = 0; pos + 8 <= size;) {
        uint32_t record, der;
        SecCertificateRef cert;
        CFDataRef data;

        memcpy(&record, table + pos, 4);
        memcpy(&der, table + pos + 4, 4);
        if (record < 8 || der > record - 8 || pos + record > size)
            break;
        data = CFDataCreate(NULL, table + pos + 8, der);
        cert = data ? SecCertificateCreateWithData(NULL, data) : NULL;
        if (data)
            CFRelease(data);
        if (cert) {
            CFArrayAppendValue(certs, cert);
            CFRelease(cert);
        }
        pos += record;
    }
    free(table);

    if (CFArrayGetCount(certs) == 0) {
        CFRelease(certs);
        return errSecNoTrustSettings;
    }
    if (certArray)
        *certArray = certs;
    else
        CFRelease(certs);
    return errSecSuccess;
}

// the roots the system trusts, Unity hands them to its own TLS code
OSStatus
SecTrustCopyAnchorCertificates(CFArrayRef *anchors)
{
	return SecTrustSettingsCopyCertificates(kSecTrustSettingsDomainSystem, anchors);
}

OSStatus
SecItemExport(CFTypeRef secItemOrArray, SecExternalFormat outputFormat,
              SecItemImportExportFlags flags, const void *keyParams,
              CFDataRef *exportedData)
{
    (void) secItemOrArray;
    (void) outputFormat;
    (void) flags;
    (void) keyParams;
    if ( exportedData )  *exportedData = NULL;
    return errSecUnimplemented;
}

/*
 * simulate_crash.m soft-links CrashReporterSupport, which PureDarwin does not
 * have. Security calls this to file a non-fatal crash report for a state it
 * can recover from, so doing nothing loses only telemetry.
 */
void __security_stackshotreport(const char *reason, int32_t code);
void __security_stackshotreport(const char *reason, int32_t code)
{
    (void)reason;
    (void)code;
}

/*
 * On macOS SecRandomCopyBytes lives in libsecurity_keychain - the vendored
 * sec core compiles its copy out under #if !TARGET_OS_OSX. arc4random_buf is
 * the same CSPRNG the framework would reach.
 */
extern void arc4random_buf(void *buf, size_t nbytes);

int SecRandomCopyBytes(SecRandomRef rnd, size_t count, void *bytes)
{
    (void)rnd;
    arc4random_buf(bytes, count);
    return errSecSuccess;
}

/*
 * simulate_crash.m soft-links CrashReporterSupport, which PureDarwin does not
 * have; these two record diagnostics for recoverable states.
 */
bool __security_simulatecrash_enabled(void);
bool __security_simulatecrash_enabled(void)
{
    return false;
}

void __security_simulatecrash(CFStringRef reason, uint32_t code);
void __security_simulatecrash(CFStringRef reason, uint32_t code)
{
    (void)reason;
    (void)code;
}

/*
 * vproc_swap_string is launchd SPI that securityd's client uses to read the
 * session's bootstrap name. PureDarwin's launchd does not export it; reporting
 * failure makes the client fall back to the system context.
 */
void *vproc_swap_string(void *vp, int64_t key, const char *inval, char **outval);
void *vproc_swap_string(void *vp, int64_t key, const char *inval, char **outval)
{
    (void)vp;
    (void)key;
    (void)inval;
    if (outval != NULL)
        *outval = NULL;
    return (void *)-1;
}

/*
 * On macOS this lives in libsecurity_keychain's SecBase.cpp, where it maps a
 * few hundred OSStatus values to localised strings out of the framework's
 * bundle. PureDarwin has no such bundle, so callers get the numeric form -
 * which is what the real one falls back to for an unrecognised status anyway.
 */
CFStringRef SecCopyErrorMessageString(OSStatus status, void *reserved)
{
    (void)reserved;
    return CFStringCreateWithFormat(kCFAllocatorDefault, NULL,
                                    CFSTR("OSStatus %d"), (int)status);
}

/*
 * SecureObjectSync is not vendored, but SecCFError.c annotates every error it
 * builds with these two keys. Values match Apple's SOSInternal.m so an error
 * dictionary produced here reads the same as one from a full Security.
 */
const CFStringRef kSOSErrorDomain = CFSTR("com.apple.security.sos.error");
const CFStringRef kSOSCountKey = CFSTR("numberOfErrorsDeep");

// the deprecated name for SecCertificateCopyKey, which Firefox still links
OSStatus SecCertificateCopyPublicKey(SecCertificateRef certificate, SecKeyRef *key)
{
    if (certificate == NULL || key == NULL)
        return errSecParam;
    *key = SecCertificateCopyKey(certificate);
    return *key != NULL ? errSecSuccess : errSecDecode;
}

// the digest transform's attributes and the SHA-2 family's name
const CFStringRef kSecDigestTypeAttribute = CFSTR("DigestType");
const CFStringRef kSecDigestLengthAttribute = CFSTR("DigestLength");
const CFStringRef kSecDigestSHA2 = CFSTR("SHA2");

// an item set this library returns is one block, the items and their names and values follow the header
static AuthorizationRights *copyItemSet(const AuthorizationRights *rights)
{
    size_t size = sizeof(AuthorizationItemSet) + rights->count * sizeof(AuthorizationItem);
    for ( UInt32 i = 0; i < rights->count; i++ )
        size += strlen(rights->items[i].name) + 1 + rights->items[i].valueLength;

    AuthorizationItemSet *set = calloc(1, size);
    if ( set == NULL )  return NULL;
    AuthorizationItem *items = (AuthorizationItem *) (set + 1);
    char *data = (char *) (items + rights->count);
    set->count = rights->count;
    set->items = items;
    for ( UInt32 i = 0; i < rights->count; i++ ) {
        size_t len = strlen(rights->items[i].name) + 1;
        memcpy(data, rights->items[i].name, len);
        items[i].name = data;
        data += len;
        items[i].flags = rights->items[i].flags;
        items[i].valueLength = rights->items[i].valueLength;
        if ( rights->items[i].valueLength && rights->items[i].value ) {
            memcpy(data, rights->items[i].value, rights->items[i].valueLength);
            items[i].value = data;
            data += rights->items[i].valueLength;
        }
    }
    return set;
}

OSStatus AuthorizationFreeItemSet(AuthorizationItemSet *set)
{
    if ( set == NULL )  return errAuthorizationInvalidSet;
    free(set);
    return errAuthorizationSuccess;
}

// only a right this process set can be removed, see the rights policy above
OSStatus AuthorizationRightRemove(AuthorizationRef authorization, const char *rightName)
{
    CFStringRef name = copyRightName(rightName);
    Boolean found = false;

    (void) authorization;
    if ( name == NULL )  return errAuthorizationInvalidPointer;
    pthread_mutex_lock(&rightsLock);
    if ( processRights && CFDictionaryContainsKey(processRights, name) ) {
        CFDictionaryRemoveValue(processRights, name);
        found = true;
    }
    pthread_mutex_unlock(&rightsLock);
    CFRelease(name);
    return found ? errAuthorizationSuccess : errAuthorizationDenied;
}
