/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/*
 * Bonjour over the DNSService API in libSystem, which talks to mdnsd. Each
 * operation owns a DNSServiceRef whose socket is a source on the run loops the
 * object is scheduled in, so delegates hear from it on the thread they expect.
 */

#import <Foundation/NSNetServices.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSRunLoop.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dns_sd.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <string.h>
#include <stdlib.h>

NSString * const NSNetServicesErrorCode = @"NSNetServicesErrorCode";
NSString * const NSNetServicesErrorDomain = @"NSNetServicesErrorDomain";

/* The run loops and modes an object is scheduled in. */
__attribute__((visibility("hidden")))
@interface _NSNetServiceSchedule : NSObject {
@public
    CFMutableArrayRef _loops;
    NSMutableArray *_modes;
}
@end

@implementation _NSNetServiceSchedule

- (instancetype)init {
    self = [super init];
    if (self != nil) {
        _loops = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
        _modes = [[NSMutableArray alloc] init];
        [self addRunLoop:CFRunLoopGetCurrent() mode:NSDefaultRunLoopMode];
    }
    return self;
}

- (void)dealloc {
    CFRelease(_loops);
    [_modes release];
    [super dealloc];
}

- (CFIndex)indexOfRunLoop:(CFRunLoopRef)loop mode:(NSString *)mode {
    for (CFIndex i = 0; i < CFArrayGetCount(_loops); i++) {
        if (CFArrayGetValueAtIndex(_loops, i) == loop && [[_modes objectAtIndex:i] isEqual:mode]) {
            return i;
        }
    }
    return kCFNotFound;
}

- (void)addRunLoop:(CFRunLoopRef)loop mode:(NSString *)mode {
    if ([self indexOfRunLoop:loop mode:mode] == kCFNotFound) {
        CFArrayAppendValue(_loops, loop);
        [_modes addObject:mode];
    }
}

- (void)removeRunLoop:(CFRunLoopRef)loop mode:(NSString *)mode {
    CFIndex i = [self indexOfRunLoop:loop mode:mode];

    if (i != kCFNotFound) {
        CFArrayRemoveValueAtIndex(_loops, i);
        [_modes removeObjectAtIndex:i];
    }
}

@end

/* One DNSServiceRef and the run loop source that reads its answers. */
__attribute__((visibility("hidden")))
@interface _NSNetServiceLink : NSObject {
@public
    DNSServiceRef _ref;
    id _owner;
    CFSocketRef _socket;
    CFRunLoopSourceRef _runLoopSource;
}
- (void)close;
@end

static void _linkReadable(CFSocketRef socket, CFSocketCallBackType type, CFDataRef address,
                          const void *data, void *info) {
    _NSNetServiceLink *link = [(_NSNetServiceLink *)info retain];
    id owner = [link->_owner retain];

    /* A delegate may stop or release the owner in here, which closes the link. */
    if (link->_ref != NULL &&
        DNSServiceProcessResult(link->_ref) != kDNSServiceErr_NoError) {
        /* mdnsd is gone, its closed socket would stay readable for ever. */
        [link close];
    }
    [owner release];
    [link release];
}

@implementation _NSNetServiceLink

- (instancetype)initWithRef:(DNSServiceRef)ref owner:(id)owner
                   schedule:(_NSNetServiceSchedule *)schedule {
    self = [super init];
    if (self != nil) {
        CFSocketContext context = { 0, self, NULL, NULL, NULL };

        _ref = ref;
        _owner = owner;
        _socket = CFSocketCreateWithNative(NULL, DNSServiceRefSockFD(ref),
                                           kCFSocketReadCallBack, _linkReadable, &context);
        if (_socket != NULL) {
            /* The socket belongs to the DNSServiceRef. */
            CFSocketSetSocketFlags(_socket, CFSocketGetSocketFlags(_socket) &
                                            ~kCFSocketCloseOnInvalidate);
            _runLoopSource = CFSocketCreateRunLoopSource(NULL, _socket, 0);
        }
        for (CFIndex i = 0; i < CFArrayGetCount(schedule->_loops); i++) {
            [self addToRunLoop:(CFRunLoopRef)CFArrayGetValueAtIndex(schedule->_loops, i)
                          mode:[schedule->_modes objectAtIndex:i]];
        }
    }
    return self;
}

- (void)addToRunLoop:(CFRunLoopRef)loop mode:(NSString *)mode {
    if (_runLoopSource != NULL) {
        CFRunLoopAddSource(loop, _runLoopSource, (CFStringRef)mode);
        CFRunLoopWakeUp(loop);
    }
}

- (void)removeFromRunLoop:(CFRunLoopRef)loop mode:(NSString *)mode {
    if (_runLoopSource != NULL) {
        CFRunLoopRemoveSource(loop, _runLoopSource, (CFStringRef)mode);
    }
}

- (void)close {
    _owner = nil;
    if (_runLoopSource != NULL) {
        CFRunLoopSourceInvalidate(_runLoopSource);
        CFRelease(_runLoopSource);
        _runLoopSource = NULL;
    }
    if (_socket != NULL) {
        CFSocketInvalidate(_socket);
        CFRelease(_socket);
        _socket = NULL;
    }
    if (_ref != NULL) {
        DNSServiceRefDeallocate(_ref);
        _ref = NULL;
    }
}

- (void)dealloc {
    [self close];
    [super dealloc];
}

@end

static NSDictionary *_errorDictionary(DNSServiceErrorType error) {
    NSInteger code;

    switch (error) {
        case kDNSServiceErr_NameConflict: code = NSNetServicesCollisionError; break;
        case kDNSServiceErr_NoSuchName:
        case kDNSServiceErr_NoSuchRecord: code = NSNetServicesNotFoundError; break;
        case kDNSServiceErr_BadParam: code = NSNetServicesBadArgumentError; break;
        case kDNSServiceErr_Invalid: code = NSNetServicesInvalidError; break;
        case kDNSServiceErr_Timeout: code = NSNetServicesTimeoutError; break;
        default: code = NSNetServicesUnknownError; break;
    }
    return [NSDictionary dictionaryWithObjectsAndKeys:
        [NSNumber numberWithInteger:code], NSNetServicesErrorCode,
        [NSNumber numberWithInt:(int)error], NSNetServicesErrorDomain, nil];
}

@implementation NSNetService {
    _NSNetServiceSchedule *_schedule;
    _NSNetServiceLink *_addressLink;
    _NSNetServiceLink *_monitorLink;
    CFRunLoopTimerRef _timeout;
    BOOL _publishing;
    BOOL _addressesChanged;
}

- (instancetype)initWithDomain:(NSString *)domain type:(NSString *)type
                          name:(NSString *)name {
    return [self initWithDomain:domain type:type name:name port:-1];
}

- (instancetype)initWithDomain:(NSString *)domain type:(NSString *)type
                          name:(NSString *)name port:(int)port {
    self = [super init];
    if (self != nil) {
        _domain = [domain copy];
        _type = [type copy];
        _name = [name copy];
        _port = port;
        _addresses = [[NSMutableArray alloc] init];
        _schedule = [[_NSNetServiceSchedule alloc] init];
    }
    return self;
}

- (void)dealloc {
    [self _close];
    [self stopMonitoring];
    [_schedule release];
    [_domain release];
    [_type release];
    [_name release];
    [_hostName release];
    [_addresses release];
    [_txtRecord release];
    [super dealloc];
}

/* The same service found again is a new object, removals must still match. */
- (BOOL)isEqual:(id)other {
    if (other == self) {
        return YES;
    }
    return [other isKindOfClass:[NSNetService class]] &&
        [_name isEqual:[other name]] && [_type isEqual:[other type]] &&
        [_domain isEqual:[other domain]];
}

- (NSUInteger)hash {
    return [_name hash] ^ [_type hash];
}

- (NSString *)domain { return _domain; }
- (NSString *)type { return _type; }
- (NSString *)name { return _name; }
- (NSString *)hostName { return _hostName; }
- (NSArray *)addresses { return _addresses; }
- (NSInteger)port { return _port; }

- (void)setDelegate:(id<NSNetServiceDelegate>)delegate { _delegate = delegate; }
- (id<NSNetServiceDelegate>)delegate { return _delegate; }

- (NSData *)TXTRecordData { return _txtRecord; }

- (BOOL)setTXTRecordData:(NSData *)recordData {
    [recordData retain];
    [_txtRecord release];
    _txtRecord = recordData;
    if (_publishing && _sdRef != NULL) {
        return DNSServiceUpdateRecord((DNSServiceRef)_sdRef, NULL, 0,
            (uint16_t)[recordData length], [recordData bytes], 0) == kDNSServiceErr_NoError;
    }
    return YES;
}

static void _registerReply(DNSServiceRef ref, DNSServiceFlags flags,
                           DNSServiceErrorType error, const char *name,
                           const char *type, const char *domain, void *context) {
    NSNetService *service = (NSNetService *)context;

    if (error == kDNSServiceErr_NoError) {
        if ([[service delegate] respondsToSelector:@selector(netServiceDidPublish:)]) {
            [[service delegate] netServiceDidPublish:service];
        }
    } else if ([[service delegate] respondsToSelector:@selector(netService:didNotPublish:)]) {
        [[service delegate] netService:service didNotPublish:_errorDictionary(error)];
    }
}

- (void)_startLink:(DNSServiceRef)ref {
    _sdRef = ref;
    _source = [[_NSNetServiceLink alloc] initWithRef:ref owner:self schedule:_schedule];
}

/* Ends publishing or resolving without telling the delegate. */
- (void)_close {
    if (_timeout != NULL) {
        CFRunLoopTimerInvalidate(_timeout);
        CFRelease(_timeout);
        _timeout = NULL;
    }
    [_addressLink close];
    [_addressLink release];
    _addressLink = nil;
    [_source close];
    [_source release];
    _source = nil;
    _sdRef = NULL;
    _publishing = NO;
}

- (void)publish {
    [self publishWithOptions:0];
}

- (void)publishWithOptions:(NSNetServiceOptions)options {
    if (_sdRef != NULL) {
        return;
    }
    if ([_delegate respondsToSelector:@selector(netServiceWillPublish:)]) {
        [_delegate netServiceWillPublish:self];
    }

    DNSServiceRef ref = NULL;
    DNSServiceFlags flags = (options & NSNetServiceNoAutoRename) ? kDNSServiceFlagsNoAutoRename : 0;
    DNSServiceErrorType error = DNSServiceRegister(&ref, flags, 0,
        [_name UTF8String], [_type UTF8String],
        ([_domain length] > 0) ? [_domain UTF8String] : NULL, NULL,
        htons((uint16_t)_port),
        (uint16_t)[_txtRecord length],
        [_txtRecord length] > 0 ? [_txtRecord bytes] : NULL,
        _registerReply, self);

    if (error != kDNSServiceErr_NoError) {
        if ([_delegate respondsToSelector:@selector(netService:didNotPublish:)]) {
            [_delegate netService:self didNotPublish:_errorDictionary(error)];
        }
        return;
    }
    [self _startLink:ref];
    _publishing = YES;
}

static void _addressReply(DNSServiceRef ref, DNSServiceFlags flags,
                          uint32_t interfaceIndex, DNSServiceErrorType error,
                          const char *hostname, const struct sockaddr *address,
                          uint32_t ttl, void *context) {
    [(NSNetService *)context _address:(error == kDNSServiceErr_NoError) ? address : NULL
                                added:(flags & kDNSServiceFlagsAdd) ? YES : NO
                           moreComing:(flags & kDNSServiceFlagsMoreComing) ? YES : NO];
}

- (void)_address:(const struct sockaddr *)address added:(BOOL)added moreComing:(BOOL)moreComing {
    if (address != NULL) {
        NSMutableData *data = [NSMutableData dataWithBytes:address length:address->sa_len];

        /* sin_port and sin6_port sit at the same place. */
        if (address->sa_family == AF_INET || address->sa_family == AF_INET6) {
            ((struct sockaddr_in *)[data mutableBytes])->sin_port = htons((uint16_t)_port);
        }
        if (added && ![_addresses containsObject:data]) {
            [_addresses addObject:data];
            _addressesChanged = YES;
        } else if (!added && [_addresses containsObject:data]) {
            [_addresses removeObject:data];
            _addressesChanged = YES;
        }
    }
    if (moreComing || !_addressesChanged) {
        return;
    }
    _addressesChanged = NO;
    if ([_addresses count] > 0 &&
        [_delegate respondsToSelector:@selector(netServiceDidResolveAddress:)]) {
        [_delegate netServiceDidResolveAddress:self];
    }
}

static void _resolveReply(DNSServiceRef ref, DNSServiceFlags flags,
                          uint32_t interfaceIndex, DNSServiceErrorType error,
                          const char *fullname, const char *hosttarget,
                          uint16_t port, uint16_t txtLen,
                          const unsigned char *txtRecord, void *context) {
    NSNetService *service = (NSNetService *)context;

    if (error != kDNSServiceErr_NoError) {
        [service _failedToResolve:error];
        return;
    }
    [service _resolvedHost:hosttarget port:ntohs(port) interface:interfaceIndex
                       txt:[NSData dataWithBytes:txtRecord length:txtLen]];
}

- (void)_failedToResolve:(DNSServiceErrorType)error {
    [self _close];
    if ([_delegate respondsToSelector:@selector(netService:didNotResolve:)]) {
        [_delegate netService:self didNotResolve:_errorDictionary(error)];
    }
}

- (void)_resolvedHost:(const char *)host port:(uint16_t)port interface:(uint32_t)interface
                  txt:(NSData *)txt {
    NSString *name = (host != NULL) ? [NSString stringWithUTF8String:host] : nil;
    DNSServiceRef ref = NULL;

    if (_addressLink != nil && _port == port && [_hostName isEqual:name]) {
        [self setTXTRecordData:txt];
        return;
    }
    [name retain];
    [_hostName release];
    _hostName = name;
    _port = port;
    [self setTXTRecordData:txt];

    /* The name alone is no use to a delegate, it waits for addresses. */
    [_addressLink close];
    [_addressLink release];
    _addressLink = nil;
    [_addresses removeAllObjects];

    DNSServiceErrorType error = DNSServiceGetAddrInfo(&ref, 0, interface,
        kDNSServiceProtocol_IPv4 | kDNSServiceProtocol_IPv6, host, _addressReply, self);

    if (error != kDNSServiceErr_NoError) {
        [self _failedToResolve:error];
        return;
    }
    _addressLink = [[_NSNetServiceLink alloc] initWithRef:ref owner:self schedule:_schedule];
}

static void _resolveTimedOut(CFRunLoopTimerRef timer, void *info) {
    NSNetService *service = [(NSNetService *)info retain];

    if ([[service addresses] count] == 0) {
        [service _failedToResolve:kDNSServiceErr_Timeout];
    } else {
        [service stop];
    }
    [service release];
}

- (void)resolve {
    [self resolveWithTimeout:5.0];
}

- (void)resolveWithTimeout:(NSTimeInterval)timeout {
    if (_sdRef != NULL) {
        return;
    }
    if ([_delegate respondsToSelector:@selector(netServiceWillResolve:)]) {
        [_delegate netServiceWillResolve:self];
    }

    DNSServiceRef ref = NULL;
    DNSServiceErrorType error = DNSServiceResolve(&ref, 0, 0,
        [_name UTF8String], [_type UTF8String],
        ([_domain length] > 0) ? [_domain UTF8String] : "local.",
        _resolveReply, self);

    if (error != kDNSServiceErr_NoError) {
        if ([_delegate respondsToSelector:@selector(netService:didNotResolve:)]) {
            [_delegate netService:self didNotResolve:_errorDictionary(error)];
        }
        return;
    }
    [_addresses removeAllObjects];
    _addressesChanged = NO;
    [self _startLink:ref];

    /* No timeout means it goes on until somebody stops it. */
    if (timeout > 0.0) {
        CFRunLoopTimerContext timerContext = { 0, self, NULL, NULL, NULL };

        _timeout = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + timeout, 0, 0, 0,
                                        _resolveTimedOut, &timerContext);
        for (CFIndex i = 0; i < CFArrayGetCount(_schedule->_loops); i++) {
            CFRunLoopAddTimer((CFRunLoopRef)CFArrayGetValueAtIndex(_schedule->_loops, i), _timeout,
                              (CFStringRef)[_schedule->_modes objectAtIndex:i]);
        }
    }
}

- (void)stop {
    if (_source == nil) {
        return;
    }
    [self _close];
    if ([_delegate respondsToSelector:@selector(netServiceDidStop:)]) {
        [_delegate netServiceDidStop:self];
    }
}

static void _monitorReply(DNSServiceRef ref, DNSServiceFlags flags,
                          uint32_t interfaceIndex, DNSServiceErrorType error,
                          const char *fullname, uint16_t rrtype, uint16_t rrclass,
                          uint16_t rdlen, const void *rdata, uint32_t ttl, void *context) {
    NSNetService *service = (NSNetService *)context;

    if (error != kDNSServiceErr_NoError || !(flags & kDNSServiceFlagsAdd)) {
        return;
    }

    NSData *data = [NSData dataWithBytes:rdata length:rdlen];

    [service setTXTRecordData:data];
    if ([[service delegate] respondsToSelector:@selector(netService:didUpdateTXTRecordData:)]) {
        [[service delegate] netService:service didUpdateTXTRecordData:data];
    }
}

/* Watches the TXT record, apart from publishing and resolving. */
- (void)startMonitoring {
    char fullName[kDNSServiceMaxDomainName];
    DNSServiceRef ref = NULL;

    if (_monitorLink != nil ||
        DNSServiceConstructFullName(fullName, [_name UTF8String], [_type UTF8String],
            ([_domain length] > 0) ? [_domain UTF8String] : "local.") != kDNSServiceErr_NoError) {
        return;
    }
    if (DNSServiceQueryRecord(&ref, kDNSServiceFlagsLongLivedQuery, 0, fullName,
            kDNSServiceType_TXT, kDNSServiceClass_IN, _monitorReply, self)
        == kDNSServiceErr_NoError) {
        _monitorLink = [[_NSNetServiceLink alloc] initWithRef:ref owner:self schedule:_schedule];
    }
}

- (void)stopMonitoring {
    [_monitorLink close];
    [_monitorLink release];
    _monitorLink = nil;
}

- (void)scheduleInRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode {
    CFRunLoopRef loop = [runLoop getCFRunLoop];

    [_schedule addRunLoop:loop mode:mode];
    [_source addToRunLoop:loop mode:mode];
    [_addressLink addToRunLoop:loop mode:mode];
    [_monitorLink addToRunLoop:loop mode:mode];
    if (_timeout != NULL) {
        CFRunLoopAddTimer(loop, _timeout, (CFStringRef)mode);
    }
}

- (void)removeFromRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode {
    CFRunLoopRef loop = [runLoop getCFRunLoop];

    [_schedule removeRunLoop:loop mode:mode];
    [_source removeFromRunLoop:loop mode:mode];
    [_addressLink removeFromRunLoop:loop mode:mode];
    [_monitorLink removeFromRunLoop:loop mode:mode];
    if (_timeout != NULL) {
        CFRunLoopRemoveTimer(loop, _timeout, (CFStringRef)mode);
    }
}

+ (NSDictionary *)dictionaryFromTXTRecordData:(NSData *)txtData {
    NSMutableDictionary *result = [NSMutableDictionary dictionary];
    const unsigned char *bytes = [txtData bytes];
    NSUInteger length = [txtData length];
    NSUInteger offset = 0;

    /* Each entry is a length byte followed by "key=value". */
    while (offset < length) {
        NSUInteger entryLength = bytes[offset++];

        if (entryLength == 0 || offset + entryLength > length) {
            break;
        }

        const unsigned char *entry = bytes + offset;
        const unsigned char *equals = memchr(entry, '=', entryLength);

        if (equals != NULL) {
            NSString *key = [[[NSString alloc] initWithBytes:entry
                                                      length:(NSUInteger)(equals - entry)
                                                    encoding:NSUTF8StringEncoding] autorelease];
            NSData *value = [NSData dataWithBytes:equals + 1
                                           length:entryLength - (NSUInteger)(equals - entry) - 1];

            if (key != nil) {
                [result setObject:value forKey:key];
            }
        }
        offset += entryLength;
    }
    return result;
}

+ (NSData *)dataFromTXTRecordDictionary:(NSDictionary *)txtDictionary {
    NSMutableData *result = [NSMutableData data];

    for (NSString *key in [txtDictionary allKeys]) {
        id value = [txtDictionary objectForKey:key];
        NSData *valueData = [value isKindOfClass:[NSData class]]
            ? value : [[value description] dataUsingEncoding:NSUTF8StringEncoding];
        NSData *keyData = [key dataUsingEncoding:NSUTF8StringEncoding];
        NSUInteger total = [keyData length] + 1 + [valueData length];

        if (total > 255) {
            continue;
        }

        unsigned char prefix = (unsigned char)total;

        [result appendBytes:&prefix length:1];
        [result appendData:keyData];
        [result appendBytes:"=" length:1];
        [result appendData:valueData];
    }
    return result;
}

@end

@implementation NSNetServiceBrowser {
    _NSNetServiceSchedule *_schedule;
    /* how many interfaces each of _services was found on */
    NSMutableArray *_counts;
}

- (instancetype)init {
    self = [super init];
    if (self != nil) {
        _services = [[NSMutableArray alloc] init];
        _counts = [[NSMutableArray alloc] init];
        _schedule = [[_NSNetServiceSchedule alloc] init];
    }
    return self;
}

- (void)dealloc {
    [self _close];
    [_schedule release];
    [_counts release];
    [_services release];
    [super dealloc];
}

- (void)setDelegate:(id<NSNetServiceBrowserDelegate>)delegate { _delegate = delegate; }
- (id<NSNetServiceBrowserDelegate>)delegate { return _delegate; }

static void _browseReply(DNSServiceRef ref, DNSServiceFlags flags,
                         uint32_t interfaceIndex, DNSServiceErrorType error,
                         const char *name, const char *type, const char *domain,
                         void *context) {
    NSNetServiceBrowser *browser = (NSNetServiceBrowser *)context;

    if (error != kDNSServiceErr_NoError) {
        if ([[browser delegate] respondsToSelector:@selector(netServiceBrowser:didNotSearch:)]) {
            [[browser delegate] netServiceBrowser:browser
                                     didNotSearch:_errorDictionary(error)];
        }
        return;
    }
    [browser _service:name type:type domain:domain
                added:(flags & kDNSServiceFlagsAdd) ? YES : NO
              moreComing:(flags & kDNSServiceFlagsMoreComing) ? YES : NO];
}

- (void)_service:(const char *)name type:(const char *)type
          domain:(const char *)domain added:(BOOL)added moreComing:(BOOL)moreComing {
    NSNetService *service = [[[NSNetService alloc]
        initWithDomain:(domain != NULL) ? [NSString stringWithUTF8String:domain] : @""
                  type:(type != NULL) ? [NSString stringWithUTF8String:type] : @""
                  name:(name != NULL) ? [NSString stringWithUTF8String:name] : @""] autorelease];

    NSUInteger index = [_services indexOfObject:service];
    NSInteger count = (index != NSNotFound) ? [[_counts objectAtIndex:index] integerValue] : 0;

    /* A service seen on two interfaces is still one service. */
    if (added && count > 0) {
        [_counts replaceObjectAtIndex:index withObject:[NSNumber numberWithInteger:count + 1]];
        return;
    }
    if (!added && count != 1) {
        if (count > 1) {
            [_counts replaceObjectAtIndex:index withObject:[NSNumber numberWithInteger:count - 1]];
        }
        return;
    }
    if (added) {
        [_services addObject:service];
        [_counts addObject:[NSNumber numberWithInteger:1]];
        if ([_delegate respondsToSelector:@selector(netServiceBrowser:didFindService:moreComing:)]) {
            [_delegate netServiceBrowser:self didFindService:service moreComing:moreComing];
        }
    } else {
        /* Hand back the object the delegate got when it was found. */
        service = [[[_services objectAtIndex:index] retain] autorelease];
        [_services removeObjectAtIndex:index];
        [_counts removeObjectAtIndex:index];
        if ([_delegate respondsToSelector:@selector(netServiceBrowser:didRemoveService:moreComing:)]) {
            [_delegate netServiceBrowser:self didRemoveService:service moreComing:moreComing];
        }
    }
}

- (void)searchForServicesOfType:(NSString *)type inDomain:(NSString *)domain {
    if (_sdRef != NULL) {
        return;
    }
    if ([_delegate respondsToSelector:@selector(netServiceBrowserWillSearch:)]) {
        [_delegate netServiceBrowserWillSearch:self];
    }

    DNSServiceRef ref = NULL;
    DNSServiceErrorType error = DNSServiceBrowse(&ref, 0, 0,
        [type UTF8String], ([domain length] > 0) ? [domain UTF8String] : "local.",
        _browseReply, self);

    if (error != kDNSServiceErr_NoError) {
        if ([_delegate respondsToSelector:@selector(netServiceBrowser:didNotSearch:)]) {
            [_delegate netServiceBrowser:self didNotSearch:_errorDictionary(error)];
        }
        return;
    }
    _sdRef = ref;
    _source = [[_NSNetServiceLink alloc] initWithRef:ref owner:self schedule:_schedule];
}

/* Domain enumeration is not wired to DNSServiceEnumerateDomains yet; report
 * no domains rather than appearing to search. */
- (void)searchForBrowsableDomains {
    if ([_delegate respondsToSelector:@selector(netServiceBrowser:didNotSearch:)]) {
        [_delegate netServiceBrowser:self
                       didNotSearch:_errorDictionary(kDNSServiceErr_Unsupported)];
    }
}

- (void)searchForRegistrationDomains {
    [self searchForBrowsableDomains];
}

- (void)_close {
    [_source close];
    [_source release];
    _source = nil;
    _sdRef = NULL;
    [_services removeAllObjects];
    [_counts removeAllObjects];
}

- (void)stop {
    if (_source == nil) {
        return;
    }
    [self _close];
    if ([_delegate respondsToSelector:@selector(netServiceBrowserDidStopSearch:)]) {
        [_delegate netServiceBrowserDidStopSearch:self];
    }
}

- (void)scheduleInRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode {
    [_schedule addRunLoop:[runLoop getCFRunLoop] mode:mode];
    [_source addToRunLoop:[runLoop getCFRunLoop] mode:mode];
}

- (void)removeFromRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode {
    [_schedule removeRunLoop:[runLoop getCFRunLoop] mode:mode];
    [_source removeFromRunLoop:[runLoop getCFRunLoop] mode:mode];
}

@end
