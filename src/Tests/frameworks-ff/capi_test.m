// capi_test.m - C functions and constants of the smaller frameworks, looked up at run time the way an app's binds are
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>
#include <xlocale.h>

static int passed, failed;
#define CHECK(c) do { if (c) passed++; else { failed++; printf("FAIL %s:%d %s\n", __func__, __LINE__, #c); } } while (0)

static void *lib;
static void open_framework(const char *name)
{
    char path[256];

    snprintf(path, sizeof(path), "/System/Library/Frameworks/%s.framework/%s", name, name);
    lib = dlopen(path, RTLD_NOW);
    if (lib == NULL)
        failed++, printf("FAIL %s\n", dlerror());
}
static void *sym(const char *name)
{
    void *p = lib ? dlsym(lib, name) : NULL;

    if (p == NULL)
        failed++, printf("FAIL no %s\n", name);
    return p;
}
static NSString *string_constant(const char *name)
{
    NSString **p = sym(name);

    return p ? *p : nil;
}

static void launch_services(void)
{
    open_framework("CoreServices");
    CFArrayRef (*all)(CFStringRef) = sym("LSCopyAllHandlersForURLScheme");
    CFStringRef (*one)(CFStringRef) = sym("LSCopyDefaultHandlerForURLScheme");
    CFArrayRef (*roles)(CFStringRef, uint32_t) = sym("LSCopyAllRoleHandlersForContentType");
    CFStringRef (*role)(CFStringRef, uint32_t) = sym("LSCopyDefaultRoleHandlerForContentType");
    CFArrayRef (*urls)(CFURLRef, uint32_t) = sym("LSCopyApplicationURLsForURL");

    CHECK([string_constant("kUTTypeVolume") isEqualToString:@"public.volume"]);
    CHECK([string_constant("kMDItemTextContent") isEqualToString:@"kMDItemTextContent"]);
    if (!all || !one || !roles || !role || !urls)
        return;
    NSArray *http = (NSArray *)all(CFSTR("http"));
    NSString *first = (NSString *)one(CFSTR("http"));
    printf("http handlers: %s, default %s\n", [[http componentsJoinedByString:@" "] UTF8String] ?: "none", [first UTF8String] ?: "none");
    // the default comes first, and both agree on whether there is one
    CHECK((http == nil) == (first == nil));
    CHECK(http == nil || [http containsObject:first]);
    CHECK([[NSSet setWithArray:http ?: @[]] count] == [http count]);
    CHECK(all(CFSTR("pd-no-such-scheme")) == NULL);
    CHECK(roles(CFSTR("org.puredarwin.no-such-type"), 0xffffffff) == NULL);
    CHECK(role(CFSTR("org.puredarwin.no-such-type"), 0xffffffff) == NULL);
    NSArray *text = (NSArray *)roles(CFSTR("public.plain-text"), 0xffffffff);
    NSString *editor = (NSString *)role(CFSTR("public.plain-text"), 0xffffffff);
    printf("plain text: %s\n", [[text componentsJoinedByString:@" "] UTF8String] ?: "none");
    CHECK(text == nil ? editor == nil : [[text objectAtIndex:0] isEqual:editor]);
    NSArray *apps = (NSArray *)urls((CFURLRef)[NSURL URLWithString:@"http://example.com"], 0xffffffff);
    CHECK([apps count] == [http count]);
}

static void core_graphics(void)
{
    __block int elements = 0;

    open_framework("CoreGraphics");
    void (*apply)(void *, void (^)(const void *)) = sym("CGPathApplyWithBlock");
    void *(*create)(void) = sym("CGPathCreateMutable");
    void (*add)(void *, const void *, CGRect) = sym("CGPathAddRect");
    bool (*preflight)(void) = sym("CGPreflightListenEventAccess");
    bool (*request)(void) = sym("CGRequestListenEventAccess");
    void *(*platform)(void *) = sym("CGFontCreateWithPlatformFont");

    if (apply && create && add) {
        void *path = create();
        add(path, NULL, (CGRect){ { 1, 2 }, { 3, 4 } });
        apply(path, ^(const void *element) { elements++; });
        CHECK(elements == 5);
    }
    CHECK(preflight && !preflight());
    CHECK(request && !request());
    CHECK(platform && platform(NULL) == NULL);
}

static void print_core(void)
{
    void *settings = NULL;
    uint32_t low = 0, high = 0, page = 0;

    open_framework("ApplicationServices");
    int (*create)(void **) = sym("PMCreatePrintSettings");
    int (*get)(void *, uint32_t *, uint32_t *) = sym("PMGetPageRange");
    int (*set)(void *, uint32_t, uint32_t) = sym("PMSetPageRange");
    int (*setLast)(void *, uint32_t, bool) = sym("PMSetLastPage");
    int (*getLast)(void *, uint32_t *) = sym("PMGetLastPage");

    if (!create || !get || !set || !setLast || !getLast)
        return;
    CHECK(create(&settings) == 0 && settings != NULL);
    CHECK(get(settings, &low, &high) == 0 && low == 1 && high > 1000);
    CHECK(set(settings, 2, 9) == 0 && get(settings, &low, &high) == 0 && low == 2 && high == 9);
    CHECK(setLast(settings, 7, false) == 0 && getLast(settings, &page) == 0 && page == 7);
    CHECK(setLast(settings, 12, false) != 0);
    CHECK(set(settings, 3, 5) == 0 && getLast(settings, &page) == 0 && page == 5);
    CHECK(set(settings, 9, 2) != 0);
    CHECK(get(NULL, &low, &high) != 0);
}

struct format { double rate; uint32_t id, flags, packet, frames, frame, channels, bits, reserved; };
struct buffer { const uint32_t capacity; void *const data; uint32_t size; };
struct stamp { double sample; uint64_t host; double scalar; uint64_t word; char smpte[24]; uint32_t flags, reserved; };
struct event { uint32_t parameter; float value; };

static void audio_callback(void *user, void *queue, struct buffer *buffer) { }

static void audio_queue(void)
{
    struct format pcm = { 44100, 'lpcm', 4 | 8, 4, 1, 4, 2, 16, 0 };
    struct buffer *a = NULL, *b = NULL;
    struct stamp when = { 0 }, start = { .sample = 5000, .flags = 1 };
    struct event volume = { 1, 0.5f }, unknown = { 77, 1 };
    void *queue = NULL;

    open_framework("AudioToolbox");
    int (*new)(const struct format *, void *, void *, void *, void *, uint32_t, void **) = sym("AudioQueueNewOutput");
    int (*allocate)(void *, uint32_t, struct buffer **) = sym("AudioQueueAllocateBuffer");
    int (*enqueue)(void *, struct buffer *, uint32_t, const void *, uint32_t, uint32_t, uint32_t, const struct event *,
                   const struct stamp *, struct stamp *) = sym("AudioQueueEnqueueBufferWithParameters");
    int (*dispose)(void *, bool) = sym("AudioQueueDispose");
    int status;

    if (!new || !allocate || !enqueue || !dispose)
        return;
    status = new(&pcm, audio_callback, NULL, NULL, NULL, 0, &queue);
    if (status != 0) {
        printf("SKIP audio queue, no output here (%d)\n", status);
        return;
    }
    CHECK(allocate(queue, 4000, &a) == 0 && allocate(queue, 4000, &b) == 0);
    a->size = b->size = 4000;
    // 1000 frames less 100 at the start and 50 at the end, so the next starts at 850
    CHECK(enqueue(queue, a, 0, NULL, 100, 50, 1, &volume, NULL, &when) == 0 && when.sample == 0 && (when.flags & 1));
    CHECK(enqueue(queue, b, 0, NULL, 0, 0, 1, &unknown, NULL, NULL) != 0);
    CHECK(enqueue(queue, b, 0, NULL, 0, 0, 1, NULL, NULL, NULL) != 0);
    CHECK(enqueue(queue, b, 0, NULL, 0, 0, 0, NULL, NULL, &when) == 0 && when.sample == 850);
    CHECK(allocate(queue, 4000, &a) == 0);
    a->size = 4000;
    CHECK(enqueue(queue, a, 0, NULL, 0, 0, 0, NULL, &start, &when) == 0 && when.sample == 5000);
    dispose(queue, true);
}

static void core_media(void)
{
    void *format = NULL;
    NSDictionary *extensions = @{ @"CVPixelAspectRatio" : @{ @"HorizontalSpacing" : @4, @"VerticalSpacing" : @3 } };

    open_framework("CoreVideo");
    CHECK([string_constant("kCVPixelBufferIOSurfaceCoreAnimationCompatibilityKey") length] > 0);
    open_framework("CoreMedia");
    int (*create)(void *, uint32_t, int32_t, int32_t, const void *, void **) = sym("CMVideoFormatDescriptionCreate");
    CGSize (*size)(void *, unsigned char, unsigned char) = sym("CMVideoFormatDescriptionGetPresentationDimensions");
    if (!create || !size)
        return;
    CHECK(create(NULL, 'avc1', 720, 480, extensions, &format) == 0);
    CHECK(size(format, 0, 0).width == 720 && size(format, 0, 0).height == 480);
    CHECK(size(format, 1, 0).width == 960 && size(format, 1, 0).height == 480);
}

// variants that apps bind from libSystem
static void lib_system(void)
{
    static const char *const names[] = { "os_retain", "vfprintf_l", "regcomp_l", "getmntinfo_r_np" };

    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (dlsym(RTLD_DEFAULT, names[i]) != NULL)
            passed++;
        else
            failed++, printf("FAIL no %s\n", names[i]);
}

static int read_letters(void *cookie, char *to, int size)
{
    int *left = cookie, n = *left < size ? *left : size;

    memset(to, 'x', n);
    *left -= n;
    return n;
}

static void lib_system_calls(void)
{
    char *(*temp)(const char *, const char *);
    FILE *(*open_with)(const void *, int (*)(void *, char *, int), void *, void *, void *);
    void *(*file_entry)(const char *), *(*table)(int), *(*search)(void *, char *, void *, void *);
    int (*format)(char **, locale_t, const char *, ...);
    double (*number)(const wchar_t *, wchar_t **, locale_t);

    lib = RTLD_DEFAULT;
    if ((temp = sym("tempnam"))) {
        char *one = temp("/tmp", "pd."), *two = temp("/tmp", "pd.");

        CHECK(one && strstr(one, "/pd.") && access(one, F_OK) != 0 && two && strcmp(one, two) != 0);
        free(one), free(two);
    }
    if ((open_with = sym("funopen"))) {
        int left = 5;
        char line[16] = "";
        FILE *file = open_with(&left, read_letters, NULL, NULL, NULL);

        CHECK(file && fgets(line, sizeof(line), file) && strcmp(line, "xxxxx") == 0);
        if (file)
            fclose(file);
    }
    if ((file_entry = sym("getfsfile")))
        CHECK(file_entry("/no such mount point") == NULL);
    if ((file_entry = sym("getfsspec")))
        CHECK(file_entry("/dev/no such disk") == NULL);
    if ((table = sym("hash_create")) && (search = sym("hash_search"))) {
        void *names = table(0);

        CHECK(search(names, "one", NULL, NULL) == NULL);
        search(names, "one", "1", NULL);
        CHECK(search(names, "one", NULL, NULL) && strcmp(search(names, "one", NULL, NULL), "1") == 0);
    }
    if ((format = sym("asprintf_l"))) {
        char *text = NULL;

        CHECK(format(&text, NULL, "%.1f", 1.5) == 3 && strcmp(text, "1.5") == 0);
        free(text);
    }
    if ((number = sym("wcstod_l")))
        CHECK(number(L"2.25", NULL, NULL) == 2.25);
    sym("vprintf_l"), sym("vsprintf_l"), sym("vasprintf_l"), sym("dispatch_queue_set_width");
}

// methods of classes looked up by name, declared here so that the test needs no framework to link
@interface NSObject (PDServices)
+ (NSInteger)authorizationStatusForEntityType:(NSUInteger)type;
- (void)requestFullAccessToEventsWithCompletion:(void (^)(BOOL, NSError *))completion;
- (NSArray *)eventsMatchingPredicate:(NSPredicate *)predicate;
- (NSPredicate *)predicateForEventsWithStartDate:(NSDate *)start endDate:(NSDate *)end calendars:(NSArray *)calendars;
+ (id)eventWithEventStore:(id)store;
- (BOOL)saveEvent:(id)event span:(NSInteger)span error:(NSError **)error;
+ (id)alarmWithRelativeOffset:(NSTimeInterval)offset;
- (void)addAlarm:(id)alarm;
- (id)initRecurrenceWithFrequency:(NSInteger)frequency interval:(NSInteger)interval end:(id)end;
+ (id)sharedManager;
- (void)loadFromPreferencesWithCompletionHandler:(void (^)(NSError *))handler;
- (void)saveToPreferencesWithCompletionHandler:(void (^)(NSError *))handler;
- (id)initWithAddress:(NSString *)address port:(NSInteger)port;
- (id)initWithInterfaceName:(NSString *)name;
- (NSSet *)scanForNetworksWithName:(NSString *)name error:(NSError **)error;
+ (id)successWithResolvedString:(NSString *)string;
+ (id)needsValue;
+ (BOOL)isExtensionEnabled;
- (NSData *)JSONRepresentation;
- (BOOL)conformsToType:(id)type;
@end

static void event_kit(void)
{
    open_framework("EventKit");
    Class Store = NSClassFromString(@"EKEventStore"), Event = NSClassFromString(@"EKEvent");
    CHECK(Store != Nil && Event != Nil && [Event superclass] == NSClassFromString(@"EKCalendarItem"));
    // restricted, so an app neither asks again nor believes it may write
    CHECK([Store authorizationStatusForEntityType:0] == 1);
    id store = [[Store alloc] init];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block BOOL granted = YES;
    __block NSInteger code = -1;
    [store requestFullAccessToEventsWithCompletion:^(BOOL ok, NSError *error) {
        granted = ok;
        code = [[error domain] isEqual:@"EKErrorDomain"] ? [error code] : -1;
        dispatch_semaphore_signal(done);
    }];
    CHECK(dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)) == 0);
    CHECK(!granted && code == 29);
    id event = [Event eventWithEventStore:store];
    NSDate *now = [NSDate date];
    [event setValue:@"lunch" forKey:@"title"];
    [event setValue:now forKey:@"startDate"];
    [event addAlarm:[NSClassFromString(@"EKAlarm") alarmWithRelativeOffset:-300]];
    CHECK([[event valueForKey:@"title"] isEqual:@"lunch"] && [[event valueForKey:@"startDate"] isEqual:now]);
    CHECK([[event valueForKey:@"hasAlarms"] boolValue] && [[[event valueForKey:@"alarms"] lastObject] valueForKey:@"relativeOffset"] != nil);
    NSError *error = nil;
    CHECK(![store saveEvent:event span:0 error:&error] && [error code] == 29);
    CHECK([[store eventsMatchingPredicate:[store predicateForEventsWithStartDate:now endDate:now calendars:nil]] isEqual:@[]]);
    BOOL raised = NO;
    @try {
        [[NSClassFromString(@"EKRecurrenceRule") alloc] initRecurrenceWithFrequency:0 interval:0 end:nil];
    } @catch (NSException *exception) {
        raised = [[exception name] isEqual:NSInvalidArgumentException];
    }
    CHECK(raised);
}

static void network_extension(void)
{
    open_framework("NetworkExtension");
    CHECK([string_constant("NEVPNStatusDidChangeNotification") length] > 0);
    id manager = [NSClassFromString(@"NEVPNManager") sharedManager];
    CHECK(manager != nil && [[[manager valueForKey:@"connection"] valueForKey:@"status"] integerValue] == 0);
    id protocol = [[NSClassFromString(@"NEVPNProtocolIKEv2") alloc] init];
    [protocol setValue:@"vpn.example" forKey:@"serverAddress"];
    [protocol setValue:@"me" forKey:@"localIdentifier"];
    [protocol setValue:@14 forKeyPath:@"IKESecurityAssociationParameters.diffieHellmanGroup"];
    id copy = [protocol copy];
    [protocol release];
    CHECK([[copy valueForKey:@"serverAddress"] isEqual:@"vpn.example"] && [[copy valueForKey:@"localIdentifier"] isEqual:@"me"]);
    CHECK([[copy valueForKeyPath:@"IKESecurityAssociationParameters.diffieHellmanGroup"] integerValue] == 14);
    [copy release];
    CHECK([[[[[NSClassFromString(@"NEOnDemandRuleConnect") alloc] init] autorelease] valueForKey:@"action"] integerValue] == 1);
    id server = [[NSClassFromString(@"NEProxyServer") alloc] initWithAddress:@"proxy.example" port:8080];
    CHECK([[server valueForKey:@"port"] integerValue] == 8080);
    __block NSInteger loaded = -1, saved = -1;
    [manager loadFromPreferencesWithCompletionHandler:^(NSError *error) { loaded = [error code]; }];
    [manager saveToPreferencesWithCompletionHandler:^(NSError *error) {
        saved = [[error domain] isEqual:string_constant("NEVPNErrorDomain")] ? [error code] : -2;
    }];
    for (int i = 0; i < 100 && saved == -1; i++)
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    CHECK(loaded == 0 && saved == 5);
}

static void small_services(void)
{
    NSError *error = nil;

    open_framework("CoreWLAN");
    id interface = [[NSClassFromString(@"CWInterface") alloc] initWithInterfaceName:@"en1"];
    CHECK([[interface valueForKey:@"interfaceName"] isEqual:@"en1"] && ![[interface valueForKey:@"powerOn"] boolValue]);
    CHECK([interface scanForNetworksWithName:nil error:&error] == nil && error != nil);
    open_framework("FinderSync");
    CHECK(NSClassFromString(@"FIFinderSyncController") && ![NSClassFromString(@"FIFinderSyncController") isExtensionEnabled]);
    open_framework("MetricKit");
    CHECK([[[[[NSClassFromString(@"MXDiagnosticPayload") alloc] init] autorelease] JSONRepresentation] length] == 2);
    open_framework("Intents");
    Class Result = NSClassFromString(@"INStringResolutionResult");
    CHECK([[Result successWithResolvedString:@"a"] isEqual:[Result successWithResolvedString:@"a"]]);
    CHECK(![[Result successWithResolvedString:@"a"] isEqual:[Result needsValue]]);
    CHECK(NSClassFromString(@"INIntentResponse") != Nil);
    open_framework("CoreMIDI");
    CHECK([string_constant("kMIDIPropertyPrivate") isEqualToString:@"private"]);
    open_framework("VideoToolbox");
    CHECK([string_constant("kVTCompressionPropertyKey_Quality") length] > 0 && [string_constant("kVTDecompressionPropertyKey_RealTime") length] > 0);
    open_framework("QuartzCore");
    CHECK([string_constant("kCAContextCIFilterBehavior") length] > 0);
    open_framework("CoreImage");
    CHECK([string_constant("kCIContextCacheIntermediates") length] > 0 && [string_constant("kCIContextHighQualityDownsample") length] > 0);
    CHECK([string_constant("kCIContextName") length] > 0 && sym("kCIFormatRGBA8"));
    open_framework("AddressBook");
    CHECK([string_constant("kABModificationDateProperty") length] > 0 && [string_constant("kABDatabaseChangedExternallyNotification") length] > 0);
    id cats = [[NSClassFromString(@"ABGroup") new] autorelease], animals = [[NSClassFromString(@"ABGroup") new] autorelease];
    id person = [[NSClassFromString(@"ABRecord") new] autorelease];
    CHECK([cats setValue:@"Cats" forProperty:string_constant("kABGroupNameProperty")] && [[cats valueForProperty:@"GroupName"] isEqual:@"Cats"]);
    CHECK([cats addMember:person] && [cats addMember:person] && [[cats members] isEqual:@[ person ]]);
    CHECK([animals addSubgroup:cats] && ![animals addSubgroup:cats] && ![cats addSubgroup:animals] && [[cats parentGroups] isEqual:@[ animals ]]);
    CHECK([cats removeMember:person] && ![cats removeMember:person] && [animals removeSubgroup:cats] && [[cats parentGroups] count] == 0);
    open_framework("UniformTypeIdentifiers");
    id python = string_constant("UTTypePythonScript"), script = string_constant("UTTypeScript"), webp = string_constant("UTTypeWebP");
    CHECK([[python valueForKey:@"identifier"] isEqual:@"public.python-script"] && [python conformsToType:script]);
    CHECK([[webp valueForKey:@"preferredFilenameExtension"] isEqual:@"webp"] && ![webp conformsToType:script]);
    CHECK([[string_constant("UTTypeResolvable") valueForKey:@"identifier"] isEqual:@"com.apple.resolvable"]);
    open_framework("CoreGraphics");
    uint64_t (*active)(int) = sym("CGSGetActiveSpace");
    void (*add)(int, CFArrayRef, CFArrayRef) = sym("CGSAddWindowsToSpaces");
    CFArrayRef (*spaces)(int, int, CFArrayRef) = sym("CGSCopySpacesForWindows");
    if (!active || !add || !spaces)
        return;
    add(0, (CFArrayRef)@[ @1 ], (CFArrayRef)@[ @(active(0)) ]);
    CHECK([(NSArray *)spaces(0, 7, (CFArrayRef)@[ @1 ]) isEqual:@[ @(active(0)) ]]);
}

// what an app without a GPU driver, a Kerberos setup or a Carbon window is told
static void absent_services(void)
{
    open_framework("OpenCL");
    int (*platforms)(unsigned, void **, unsigned *) = sym("clGetPlatformIDs");
    int (*devices)(void *, uint64_t, unsigned, void **, unsigned *) = sym("clGetDeviceIDs");
    void *(*context)(const intptr_t *, unsigned, void *const *, void *, void *, int *) = sym("clCreateContext");
    void *(*context_of)(const intptr_t *, uint64_t, void *, void *, int *) = sym("clCreateContextFromType");
    void *platform = &failed;
    unsigned count = 77;
    int error = 0;
    if (platforms && devices && context && context_of) {
        CHECK(platforms(0, NULL, &count) == -1001 && count == 0);
        // code that never checks the call gets a null platform, and the next call refuses it
        CHECK(platforms(1, &platform, NULL) == -1001 && platform == NULL);
        CHECK(devices(NULL, 1 << 2, 1, &platform, &count) == -32);
        CHECK(context(NULL, 1, &platform, NULL, NULL, &error) == NULL && error == -33);
        CHECK(context_of(NULL, 1 << 2, NULL, NULL, &error) == NULL && error == -32);
    }
    open_framework("AGL");
    void *(*choose)(const void *, int, const int *) = sym("aglChoosePixelFormat");
    unsigned (*agl_error)(void) = sym("aglGetError");
    int attributes[] = { 4, 0 };
    if (choose && agl_error)
        CHECK(choose(NULL, 0, attributes) == NULL && agl_error() == 10002 && agl_error() == 0);
    open_framework("Kerberos");
    int (*init)(void **) = sym("krb5_init_context");
    int (*password)(void *, void *, void *, const char *, void *, void *, int, const char *, void *) = sym("krb5_get_init_creds_password");
    int (*cache)(void *, void **) = sym("krb5_cc_default");
    const char *(*message)(long) = sym("error_message");
    unsigned (*initiate)(unsigned *, void *, void **, void *, void *, unsigned, unsigned, void *, void *, void **, void *, unsigned *, unsigned *) = sym("gss_init_sec_context");
    unsigned (*accept)(unsigned *, void **, void *, void *, void *, void **, void **, void *, unsigned *, unsigned *, void **) = sym("gss_accept_sec_context");
    unsigned (*verify)(unsigned *, void *, void *, void *, unsigned *) = sym("gss_verify_mic");
    void **service = sym("GSS_C_NT_HOSTBASED_SERVICE");
    void *object = &failed;
    if (!init || !password || !cache || !message || !initiate || !accept || !verify)
        return;
    CHECK(init(&object) == -1765328249 && object == NULL);
    CHECK(strstr(message(-1765328249), "configuration") != NULL);
    CHECK(password(NULL, NULL, NULL, "secret", NULL, NULL, 0, NULL, NULL) != 0);
    CHECK(cache(NULL, &object) == -1765328189 && object == NULL);
    // no call may leave a caller believing somebody was authenticated, errors sit in the upper half
    unsigned minor, flags = ~0u;
    void *state = NULL, *name = &failed;
    CHECK((initiate(&minor, NULL, &state, NULL, NULL, 0, 0, NULL, NULL, NULL, NULL, &flags, NULL) & 0xffff0000u) && state == NULL && flags == 0);
    flags = ~0u;
    CHECK((accept(&minor, &state, NULL, NULL, NULL, &name, NULL, NULL, &flags, NULL, NULL) & 0xffff0000u) && name == NULL && flags == 0);
    CHECK(verify(&minor, NULL, NULL, NULL, NULL) & 0xffff0000u);
    CHECK(service != NULL && *service != NULL);
}

static void xslt(void)
{
    void *xml = dlopen("/usr/lib/libxml2.2.dylib", RTLD_NOW);

    lib = dlopen("/usr/lib/libxslt.1.dylib", RTLD_NOW);
    if (xml == NULL || lib == NULL) {
        failed++, printf("FAIL %s\n", dlerror());
        return;
    }
    void *(*parse)(const char *) = dlsym(xml, "xmlParseDoc");
    void *(*style)(void *) = sym("xsltParseStylesheetDoc");
    void *(*apply)(void *, void *, const char **) = sym("xsltApplyStylesheet");
    int (*save)(char **, int *, void *, void *) = sym("xsltSaveResultToString");
    if (!parse || !style || !apply || !save)
        return;
    void (*exslt)(void) = dlsym(dlopen("/usr/lib/libexslt.0.dylib", RTLD_NOW), "exsltRegisterAll");
    CHECK(exslt != NULL);
    if (exslt)
        exslt();
    void *sheet = style(parse("<x:stylesheet version='1.0' xmlns:x='http://www.w3.org/1999/XSL/Transform' xmlns:m='http://exslt.org/math'>"
                              "<x:output method='text'/><x:template match='/'>max <x:value-of select='m:max(//n)'/></x:template></x:stylesheet>"));
    void *document = parse("<l><n>3</n><n>9</n><n>4</n></l>");
    char *text = NULL;
    int length = 0;
    void *result = sheet && document ? apply(sheet, document, NULL) : NULL;
    CHECK(result != NULL && save(&text, &length, result, sheet) == 0 && text != NULL && strcmp(text, "max 9") == 0);
}

int main(void)
{
    @autoreleasepool {
        lib_system_calls();
        launch_services();
        core_graphics();
        print_core();
        audio_queue();
        core_media();
        event_kit();
        network_extension();
        small_services();
        absent_services();
        xslt();
        lib_system();
    }
    printf("DONE %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
