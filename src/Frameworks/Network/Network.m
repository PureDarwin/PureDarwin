// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "Network.h"
#import <Foundation/Foundation.h>
#include <Security/SecureTransport.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern sec_protocol_options_t pd_sec_protocol_options_create(void);
extern sec_protocol_options_t pd_sec_protocol_options_copy(sec_protocol_options_t options);
extern OSStatus pd_sec_protocol_options_apply(sec_protocol_options_t options, SSLContextRef context, const char *host);
extern OSStatus pd_sec_protocol_options_verify_peer(sec_protocol_options_t options, SSLContextRef context, uint64_t timeout);
extern sec_protocol_metadata_t pd_sec_protocol_metadata_create(SSLContextRef context);

@interface PDNetworkContentContext : NSObject {
@public
    char *identifier;
    bool isFinal;
    bool isDefault;
}
@end

@implementation PDNetworkContentContext
- (void)dealloc
{
    free(identifier);
    [super dealloc];
}
@end

nw_content_context_t _nw_content_context_default_message;
nw_content_context_t _nw_content_context_default_stream;
nw_content_context_t _nw_content_context_final_message;

nw_content_context_t nw_content_context_create(const char *name)
{
    if (!name)
        return nil;
    PDNetworkContentContext *context = [[PDNetworkContentContext alloc] init];
    if (!context)
        return nil;
    context->identifier = strdup(name);
    if (!context->identifier) {
        [context release];
        return nil;
    }
    return context;
}

static nw_content_context_t MakeDefaultContext(const char *name, bool final)
{
    PDNetworkContentContext *context = nw_content_context_create(name);
    if (context) {
        context->isDefault = true;
        context->isFinal = final;
    }
    return context;
}

__attribute__((constructor))
static void InitializeDefaultContexts(void)
{
    _nw_content_context_default_message = MakeDefaultContext("defaultMessage", false);
    _nw_content_context_default_stream = MakeDefaultContext("defaultStream", false);
    _nw_content_context_final_message = MakeDefaultContext("finalMessage", true);
}

const char *nw_content_context_get_identifier(nw_content_context_t context)
{
    return context ? context->identifier : NULL;
}

bool nw_content_context_get_is_final(nw_content_context_t context)
{
    return context && context->isFinal;
}

void nw_content_context_set_is_final(nw_content_context_t context, bool final)
{
    if (context && !context->isDefault)
        context->isFinal = final;
}

@interface PDNetworkEndpoint : NSObject {
@public
    nw_endpoint_type_t type;
    struct sockaddr_storage address;
    char *hostname;
    uint16_t port;
}
@end

@implementation PDNetworkEndpoint
- (void)dealloc
{
    free(hostname);
    [super dealloc];
}
@end

void *nw_retain(void *object) { return [(id)object retain]; }
void nw_release(void *object) { [(id)object release]; }

nw_endpoint_t nw_endpoint_create_address(const struct sockaddr *value)
{
    if (!value)
        return nil;

    size_t length;
    uint16_t port;
    switch (value->sa_family) {
    case AF_INET:
        length = sizeof(struct sockaddr_in);
        if (value->sa_len != length)
            return nil;
        port = ntohs(((const struct sockaddr_in *)value)->sin_port);
        break;
    case AF_INET6:
        length = sizeof(struct sockaddr_in6);
        if (value->sa_len != length)
            return nil;
        port = ntohs(((const struct sockaddr_in6 *)value)->sin6_port);
        break;
    default:
        return nil;
    }

    PDNetworkEndpoint *endpoint = [[PDNetworkEndpoint alloc] init];
    if (endpoint) {
        endpoint->type = nw_endpoint_type_address;
        endpoint->port = port;
        memcpy(&endpoint->address, value, length);
    }
    return endpoint;
}

nw_endpoint_t nw_endpoint_create_host(const char *name, const char *service)
{
    if (!name || !*name || !service || !*service)
        return nil;

    unsigned port = 0;
    for (const char *digit = service; *digit; ++digit) {
        if (*digit < '0' || *digit > '9')
            return nil;
        port = port * 10 + (*digit - '0');
        if (port > UINT16_MAX)
            return nil;
    }

    struct sockaddr_in ipv4 = {
        .sin_len = sizeof(ipv4), .sin_family = AF_INET, .sin_port = htons(port),
    };
    if (inet_pton(AF_INET, name, &ipv4.sin_addr) == 1)
        return nw_endpoint_create_address((const struct sockaddr *)&ipv4);

    struct sockaddr_in6 ipv6 = {
        .sin6_len = sizeof(ipv6), .sin6_family = AF_INET6, .sin6_port = htons(port),
    };
    if (inet_pton(AF_INET6, name, &ipv6.sin6_addr) == 1)
        return nw_endpoint_create_address((const struct sockaddr *)&ipv6);

    PDNetworkEndpoint *endpoint = [[PDNetworkEndpoint alloc] init];
    if (!endpoint)
        return nil;
    endpoint->hostname = strdup(name);
    if (!endpoint->hostname) {
        [endpoint release];
        return nil;
    }
    endpoint->type = nw_endpoint_type_host;
    endpoint->port = port;
    return endpoint;
}

nw_endpoint_type_t nw_endpoint_get_type(nw_endpoint_t endpoint)
{
    return endpoint ? endpoint->type : nw_endpoint_type_invalid;
}

const struct sockaddr *nw_endpoint_get_address(nw_endpoint_t endpoint)
{
    return nw_endpoint_get_type(endpoint) == nw_endpoint_type_address
        ? (const struct sockaddr *)&endpoint->address : NULL;
}

const char *nw_endpoint_get_hostname(nw_endpoint_t endpoint)
{
    return endpoint ? endpoint->hostname : NULL;
}

uint16_t nw_endpoint_get_port(nw_endpoint_t endpoint)
{
    return endpoint ? endpoint->port : 0;
}

char *nw_endpoint_copy_port_string(nw_endpoint_t endpoint)
{
    if (!endpoint)
        return NULL;
    char text[6];
    snprintf(text, sizeof(text), "%u", (unsigned)endpoint->port);
    return strdup(text);
}

typedef enum { PDNetworkTCP, PDNetworkUDP, PDNetworkTLS, PDNetworkDTLS } PDNetworkProtocol;

@interface PDNetworkProtocolDefinition : NSObject {
@public
    PDNetworkProtocol protocol;
}
@end
@implementation PDNetworkProtocolDefinition
@end

@interface PDNetworkProtocolMetadata : NSObject {
@public
    nw_protocol_definition_t definition;
    sec_protocol_metadata_t securityMetadata;
}
@end
@implementation PDNetworkProtocolMetadata
- (void)dealloc
{
    [definition release];
    [(id)securityMetadata release];
    [super dealloc];
}
@end

static nw_protocol_definition_t CopyProtocolDefinition(PDNetworkProtocol protocol)
{
    nw_protocol_definition_t definition = [[PDNetworkProtocolDefinition alloc] init];
    if (definition)
        definition->protocol = protocol;
    return definition;
}

nw_protocol_definition_t nw_protocol_copy_tcp_definition(void) { return CopyProtocolDefinition(PDNetworkTCP); }
nw_protocol_definition_t nw_protocol_copy_udp_definition(void) { return CopyProtocolDefinition(PDNetworkUDP); }
nw_protocol_definition_t nw_protocol_copy_tls_definition(void) { return CopyProtocolDefinition(PDNetworkTLS); }
nw_protocol_definition_t nw_protocol_metadata_copy_definition(nw_protocol_metadata_t metadata)
{
    return metadata ? [metadata->definition retain] : nil;
}

sec_protocol_metadata_t nw_tls_copy_sec_protocol_metadata(nw_protocol_metadata_t metadata)
{
    return metadata ? (sec_protocol_metadata_t)[(id)metadata->securityMetadata retain] : NULL;
}

@interface PDNetworkProtocolOptions : NSObject {
@public
    PDNetworkProtocol protocol;
    bool disabled;
    sec_protocol_options_t securityOptions;
    struct {
        uint32_t connectionTimeout;
        uint32_t keepaliveCount;
        uint32_t keepaliveIdle;
        uint32_t keepaliveInterval;
        uint32_t maximumSegmentSize;
        bool keepaliveEnabled;
        bool noDelay;
    } tcp;
}
@end

@implementation PDNetworkProtocolOptions
- (void)dealloc
{
    [(id)securityOptions release];
    [super dealloc];
}
@end

@interface PDNetworkParameters : NSObject {
@public
    PDNetworkProtocolOptions *transport;
    PDNetworkProtocolOptions *security;
    PDNetworkEndpoint *localEndpoint;
    bool reuseLocalAddress;
}
@end

@implementation PDNetworkParameters
- (void)dealloc
{
    [transport release];
    [security release];
    [localEndpoint release];
    [super dealloc];
}
@end

const nw_parameters_configure_protocol_block_t _nw_parameters_configure_protocol_default_configuration =
    ^(nw_protocol_options_t options) { (void)options; };
const nw_parameters_configure_protocol_block_t _nw_parameters_configure_protocol_disable =
    ^(nw_protocol_options_t options) { if (options) options->disabled = true; };

static nw_protocol_options_t MakeProtocolOptions(PDNetworkProtocol protocol)
{
    PDNetworkProtocolOptions *options = [[PDNetworkProtocolOptions alloc] init];
    if (options) {
        options->protocol = protocol;
        if (protocol == PDNetworkTLS || protocol == PDNetworkDTLS) {
            options->securityOptions = pd_sec_protocol_options_create();
            if (!options->securityOptions) {
                [options release];
                return nil;
            }
        }
    }
    return options;
}

nw_protocol_options_t nw_tls_create_options(void) { return MakeProtocolOptions(PDNetworkTLS); }

sec_protocol_options_t nw_tls_copy_sec_protocol_options(nw_protocol_options_t options)
{
    return options ? (sec_protocol_options_t)[(id)options->securityOptions retain] : NULL;
}

static nw_parameters_t MakeParameters(PDNetworkProtocol protocol,
                                      nw_parameters_configure_protocol_block_t configureSecurity,
                                      nw_parameters_configure_protocol_block_t configureTransport)
{
    PDNetworkParameters *parameters = [[PDNetworkParameters alloc] init];
    if (!parameters)
        return nil;
    parameters->transport = MakeProtocolOptions(protocol);
    parameters->security = MakeProtocolOptions(protocol == PDNetworkTCP ? PDNetworkTLS : PDNetworkDTLS);
    if (!parameters->transport || !parameters->security) {
        [parameters release];
        return nil;
    }
    if (configureTransport)
        configureTransport(parameters->transport);
    if (configureSecurity)
        configureSecurity(parameters->security);
    if (parameters->transport->disabled) {
        [parameters release];
        return nil;
    }
    return parameters;
}

nw_parameters_t nw_parameters_create_secure_tcp(nw_parameters_configure_protocol_block_t tls,
                                                nw_parameters_configure_protocol_block_t tcp)
{
    return MakeParameters(PDNetworkTCP, tls, tcp);
}

nw_parameters_t nw_parameters_create_secure_udp(nw_parameters_configure_protocol_block_t dtls,
                                                nw_parameters_configure_protocol_block_t udp)
{
    return MakeParameters(PDNetworkUDP, dtls, udp);
}

nw_parameters_t nw_parameters_copy(nw_parameters_t parameters)
{
    if (!parameters)
        return nil;
    PDNetworkParameters *copy = MakeParameters(parameters->transport->protocol, nil, nil);
    if (copy) {
        sec_protocol_options_t security = pd_sec_protocol_options_copy(parameters->security->securityOptions);
        if (!security) {
            [copy release];
            return nil;
        }
        [(id)copy->security->securityOptions release];
        copy->security->securityOptions = security;
        copy->transport->tcp = parameters->transport->tcp;
        copy->security->disabled = parameters->security->disabled;
        copy->localEndpoint = [parameters->localEndpoint retain];
        copy->reuseLocalAddress = parameters->reuseLocalAddress;
    }
    return copy;
}

void nw_parameters_set_local_endpoint(nw_parameters_t parameters, nw_endpoint_t endpoint)
{
    if (parameters) {
        [endpoint retain];
        [parameters->localEndpoint release];
        parameters->localEndpoint = endpoint;
    }
}

nw_endpoint_t nw_parameters_copy_local_endpoint(nw_parameters_t parameters)
{
    return parameters ? [parameters->localEndpoint retain] : nil;
}

void nw_parameters_set_reuse_local_address(nw_parameters_t parameters, bool enabled)
{
    if (parameters)
        parameters->reuseLocalAddress = enabled;
}

bool nw_parameters_get_reuse_local_address(nw_parameters_t parameters)
{
    return parameters && parameters->reuseLocalAddress;
}

nw_protocol_options_t nw_tcp_create_options(void) { return MakeProtocolOptions(PDNetworkTCP); }
nw_protocol_options_t nw_udp_create_options(void) { return MakeProtocolOptions(PDNetworkUDP); }

void nw_tcp_options_set_connection_timeout(nw_protocol_options_t options, uint32_t seconds)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.connectionTimeout = seconds;
}

void nw_tcp_options_set_enable_keepalive(nw_protocol_options_t options, bool enabled)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.keepaliveEnabled = enabled;
}

void nw_tcp_options_set_keepalive_count(nw_protocol_options_t options, uint32_t count)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.keepaliveCount = count;
}

void nw_tcp_options_set_keepalive_idle_time(nw_protocol_options_t options, uint32_t seconds)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.keepaliveIdle = seconds;
}

void nw_tcp_options_set_keepalive_interval(nw_protocol_options_t options, uint32_t seconds)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.keepaliveInterval = seconds;
}

void nw_tcp_options_set_maximum_segment_size(nw_protocol_options_t options, uint32_t bytes)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.maximumSegmentSize = bytes;
}

void nw_tcp_options_set_no_delay(nw_protocol_options_t options, bool enabled)
{
    if (options && options->protocol == PDNetworkTCP)
        options->tcp.noDelay = enabled;
}

// interface types as nw_interface_type_t numbers them
enum { kNWInterfaceOther = 0, kNWInterfaceWiFi = 1, kNWInterfaceCellular = 2, kNWInterfaceWired = 3, kNWInterfaceLoopback = 4 };

@interface NWInterface : NSObject {
@public
    int type;
    char name[IFNAMSIZ];
}
@end
@implementation NWInterface
@end

// the path is the set of interfaces that are up and running, read when the path is made: a path with
// none is unsatisfied, as on a machine with no network
@interface PDNetworkPath : NSObject {
@public
    NSMutableArray *interfaces;
    nw_path_status_t status;
    nw_endpoint_t localEndpoint;
}
@end
@implementation PDNetworkPath
- (instancetype)init
{
    self = [super init];
    interfaces = [[NSMutableArray alloc] init];
    status = nw_path_status_unsatisfied;
    NSMutableSet *seen = [NSMutableSet set];
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) == 0) {
        for (struct ifaddrs *a = list; a; a = a->ifa_next) {
            if ((a->ifa_flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING) || !a->ifa_addr)
                continue;
            NSString *name = [NSString stringWithUTF8String:a->ifa_name];
            if ([seen containsObject:name])
                continue;
            [seen addObject:name];
            NWInterface *i = [[NWInterface alloc] init];
            strlcpy(i->name, a->ifa_name, sizeof(i->name));
            // IANA ifType ieee80211 is absent from older Darwin headers.
            const unsigned char ieee80211 = 71;
            unsigned char linkType = 0;
            if (a->ifa_addr->sa_family == AF_LINK &&
                a->ifa_addr->sa_len > offsetof(struct sockaddr_dl, sdl_type))
                linkType = ((const struct sockaddr_dl *)a->ifa_addr)->sdl_type;
            if (a->ifa_flags & IFF_LOOPBACK)
                i->type = kNWInterfaceLoopback;
            else if (linkType == ieee80211)
                i->type = kNWInterfaceWiFi;
            else if (linkType == IFT_ETHER || [name hasPrefix:@"en"] || [name hasPrefix:@"eth"])
                i->type = kNWInterfaceWired;
            else if ([name hasPrefix:@"pdp_ip"] || [name hasPrefix:@"wwan"])
                i->type = kNWInterfaceCellular;
            else
                i->type = kNWInterfaceOther;
            if (i->type != kNWInterfaceLoopback)
                status = nw_path_status_satisfied;
            [interfaces addObject:i];
            [i release];
        }
        freeifaddrs(list);
    }
    return self;
}
- (void)dealloc
{
    [interfaces release];
    [localEndpoint release];
    [super dealloc];
}
@end

@interface PDNetworkError : NSObject {
@public
    int code;
}
@end
@implementation PDNetworkError
@end

static nw_error_t CopyError(int code)
{
    PDNetworkError *error = code ? [[PDNetworkError alloc] init] : nil;
    if (error)
        error->code = code;
    return error;
}

typedef struct {
    int descriptor;
    short blockedOn;
} PDTLSIO;

static OSStatus ReadTLS(SSLConnectionRef connection, void *data, size_t *length)
{
    PDTLSIO *io = (PDTLSIO *)connection;
    ssize_t count = recv(io->descriptor, data, *length, 0);
    *length = count > 0 ? (size_t)count : 0;
    if (count > 0)
        return noErr;
    if (count == 0)
        return errSSLClosedNoNotify;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        io->blockedOn = POLLIN;
        return errSSLWouldBlock;
    }
    return errSSLClosedAbort;
}

static OSStatus WriteTLS(SSLConnectionRef connection, const void *data, size_t *length)
{
    PDTLSIO *io = (PDTLSIO *)connection;
    ssize_t count = send(io->descriptor, data, *length, MSG_NOSIGNAL);
    *length = count > 0 ? (size_t)count : 0;
    if (count > 0)
        return noErr;
    if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
        io->blockedOn = POLLOUT;
        return errSSLWouldBlock;
    }
    return errSSLClosedAbort;
}

@interface PDNetworkConnection : NSObject {
@public
    nw_endpoint_t endpoint;
    nw_parameters_t parameters;
@private
    dispatch_queue_t _queue;
    dispatch_queue_t _sendQueue;
    dispatch_queue_t _receiveQueue;
    nw_connection_state_changed_handler_t _handler;
    nw_connection_state_t _state;
    int _socket;
    int _connectionError;
    SSLContextRef _tls;
    PDTLSIO _tlsIO;
    sec_protocol_metadata_t _tlsMetadata;
}
- (void)setQueue:(dispatch_queue_t)queue;
- (void)setStateHandler:(nw_connection_state_changed_handler_t)handler;
- (void)start;
- (void)cancel;
- (void)adoptAcceptedSocket:(int)descriptor;
- (void)sendContent:(dispatch_data_t)content closeWrite:(bool)closeWrite completion:(nw_connection_send_completion_t)completion;
- (void)receiveMinimum:(uint32_t)minimum maximum:(uint32_t)maximum completion:(nw_connection_receive_completion_t)completion;
- (nw_path_t)copyCurrentPath;
- (nw_protocol_metadata_t)copyMetadataForDefinition:(nw_protocol_definition_t)definition;
@end

static int SetSocketOption(int descriptor, int level, int name, uint32_t value)
{
    if (value > INT_MAX)
        return EINVAL;
    int option = (int)value;
    return setsockopt(descriptor, level, name, &option, sizeof(option)) < 0 ? errno : 0;
}

static int ConfigureSocket(int descriptor, nw_parameters_t parameters)
{
    if (fcntl(descriptor, F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(descriptor, F_SETFL, O_NONBLOCK) < 0)
        return errno;
    int error = SetSocketOption(descriptor, SOL_SOCKET, SO_NOSIGPIPE, 1);
    if (error)
        return error;
    if (parameters->reuseLocalAddress &&
        (error = SetSocketOption(descriptor, SOL_SOCKET, SO_REUSEADDR, 1)))
        return error;
    PDNetworkProtocolOptions *options = parameters->transport;
    if (options->protocol != PDNetworkTCP)
        return 0;
    if (options->tcp.noDelay &&
        (error = SetSocketOption(descriptor, IPPROTO_TCP, TCP_NODELAY, 1)))
        return error;
    if (options->tcp.maximumSegmentSize &&
        (error = SetSocketOption(descriptor, IPPROTO_TCP, TCP_MAXSEG, options->tcp.maximumSegmentSize)))
        return error;
    if (!options->tcp.keepaliveEnabled)
        return 0;
    error = SetSocketOption(descriptor, SOL_SOCKET, SO_KEEPALIVE, 1);
    if (error)
        return error;
    if (options->tcp.keepaliveCount &&
        (error = SetSocketOption(descriptor, IPPROTO_TCP, TCP_KEEPCNT, options->tcp.keepaliveCount)))
        return error;
    if (options->tcp.keepaliveIdle &&
        (error = SetSocketOption(descriptor, IPPROTO_TCP, TCP_KEEPALIVE, options->tcp.keepaliveIdle)))
        return error;
    if (options->tcp.keepaliveInterval &&
        (error = SetSocketOption(descriptor, IPPROTO_TCP, TCP_KEEPINTVL, options->tcp.keepaliveInterval)))
        return error;
    return 0;
}

@implementation PDNetworkConnection
- (instancetype)init
{
    self = [super init];
    if (self) {
        _socket = -1;
        _sendQueue = dispatch_queue_create("org.puredarwin.network.send", DISPATCH_QUEUE_SERIAL);
        _receiveQueue = dispatch_queue_create("org.puredarwin.network.receive", DISPATCH_QUEUE_SERIAL);
    }
    return self;
}

- (void)dealloc
{
    if (_socket >= 0)
        close(_socket);
    if (_tls)
        CFRelease(_tls);
    [(id)_tlsMetadata release];
    if (_queue)
        dispatch_release(_queue);
    dispatch_release(_sendQueue);
    dispatch_release(_receiveQueue);
    [_handler release];
    [endpoint release];
    [parameters release];
    [super dealloc];
}

- (void)setQueue:(dispatch_queue_t)queue
{
    @synchronized (self) {
        if (_state != nw_connection_state_invalid || !queue)
            return;
        dispatch_retain(queue);
        if (_queue)
            dispatch_release(_queue);
        _queue = queue;
    }
}

- (void)setStateHandler:(nw_connection_state_changed_handler_t)handler
{
    @synchronized (self) {
        if (_state == nw_connection_state_cancelled)
            return;
        nw_connection_state_changed_handler_t replacement = [handler copy];
        [_handler release];
        _handler = replacement;
    }
}

// Called while holding the connection lock to enqueue transitions in order.
- (void)transition:(nw_connection_state_t)state error:(int)code
{
    _state = state;
    _connectionError = code;
    if (!_handler || !_queue)
        return;
    nw_connection_state_changed_handler_t handler = _handler;
    nw_error_t error = CopyError(code);
    dispatch_async(_queue, ^{ handler(state, error); });
    [error release];
}

- (BOOL)isPreparing
{
    @synchronized (self) {
        return _state == nw_connection_state_preparing;
    }
}

- (int)connectSocket:(int)descriptor address:(const struct sockaddr *)address deadline:(uint64_t)deadline
{
    if (connect(descriptor, address, address->sa_len) == 0)
        return 0;
    if (errno != EINPROGRESS && errno != EINTR)
        return errno;

    while ([self isPreparing]) {
        uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC);
        if (now >= deadline)
            return ETIMEDOUT;
        uint64_t remaining = (deadline - now - 1) / NSEC_PER_MSEC + 1;
        struct pollfd poller = {.fd = descriptor, .events = POLLOUT};
        int ready = poll(&poller, 1, remaining > 100 ? 100 : (int)remaining);
        if (ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        if (ready < 0)
            return errno;
        int error;
        socklen_t length = sizeof(error);
        return getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &error, &length) == 0 ? error : errno;
    }
    return ECANCELED;
}

- (int)handshakeSocket:(int)descriptor deadline:(uint64_t)deadline context:(SSLContextRef *)result
{
    SSLContextRef tls = SSLCreateContext(NULL, kSSLClientSide, kSSLStreamType);
    if (!tls)
        return ENOMEM;
    char numeric[INET6_ADDRSTRLEN];
    const char *host = endpoint->hostname;
    const struct sockaddr *address = nw_endpoint_get_address(endpoint);
    if (!host && address) {
        const void *ip = address->sa_family == AF_INET ? (const void *)&((const struct sockaddr_in *)address)->sin_addr :
            (const void *)&((const struct sockaddr_in6 *)address)->sin6_addr;
        host = inet_ntop(address->sa_family, ip, numeric, sizeof(numeric));
    }
    OSStatus status = pd_sec_protocol_options_apply(parameters->security->securityOptions, tls, host);
    if (!status)
        status = SSLSetIOFuncs(tls, ReadTLS, WriteTLS);
    _tlsIO = (PDTLSIO){.descriptor = descriptor};
    if (!status)
        status = SSLSetConnection(tls, &_tlsIO);
    int error = status == errSecUnimplemented ? EPROTONOSUPPORT : (status ? EINVAL : 0);
    while (!error) {
        if (![self isPreparing]) {
            error = ECANCELED;
            break;
        }
        _tlsIO.blockedOn = POLLIN;
        status = SSLHandshake(tls);
        if (status == noErr) {
            *result = tls;
            return 0;
        }
        if (status == errSSLPeerAuthCompleted) {
            uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC);
            status = now >= deadline ? errSSLNetworkTimeout :
                pd_sec_protocol_options_verify_peer(parameters->security->securityOptions, tls, deadline - now);
            if (!status)
                continue;
            error = status == errSSLNetworkTimeout ? ETIMEDOUT : EACCES;
            break;
        }
        if (status != errSSLWouldBlock) {
            error = status == errSSLXCertChainInvalid ? EACCES : EPROTO;
            break;
        }
        uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC);
        if (now >= deadline) {
            error = ETIMEDOUT;
            break;
        }
        uint64_t remaining = (deadline - now - 1) / NSEC_PER_MSEC + 1;
        struct pollfd poller = {.fd = descriptor, .events = _tlsIO.blockedOn};
        if (poll(&poller, 1, remaining > 100 ? 100 : (int)remaining) < 0 && errno != EINTR)
            error = errno;
    }
    CFRelease(tls);
    return error;
}

- (void)connectEndpoint
{
    int error = EHOSTUNREACH;
    int descriptor = -1;
    struct addrinfo *resolved = NULL;
    SSLContextRef tls = NULL;
    bool secure = !parameters->security->disabled;
    if (secure && parameters->transport->protocol != PDNetworkTCP) {
        error = EPROTONOSUPPORT;
    } else {
        int type = parameters->transport->protocol == PDNetworkTCP ? SOCK_STREAM : SOCK_DGRAM;
        struct addrinfo single = {.ai_socktype = type};
        struct addrinfo *addresses = NULL;
        const struct sockaddr *address = nw_endpoint_get_address(endpoint);
        if (address) {
            single.ai_family = address->sa_family;
            single.ai_addr = (struct sockaddr *)address;
            addresses = &single;
        } else {
            struct addrinfo hints = {.ai_socktype = type, .ai_flags = AI_NUMERICSERV};
            char port[6];
            snprintf(port, sizeof(port), "%u", (unsigned)endpoint->port);
            int lookup = getaddrinfo(endpoint->hostname, port, &hints, &resolved);
            if (!lookup)
                addresses = resolved;
            else if (lookup == EAI_SYSTEM)
                error = errno;
        }
        uint32_t seconds = parameters->transport->tcp.connectionTimeout;
        uint64_t deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC) +
            (uint64_t)(seconds ? seconds : 30) * NSEC_PER_SEC;
        const struct sockaddr *local = nw_endpoint_get_address(parameters->localEndpoint);
        if (parameters->localEndpoint && !local) {
            addresses = NULL;
            error = EINVAL;
        }
        for (struct addrinfo *entry = addresses; entry && [self isPreparing]; entry = entry->ai_next) {
            if (local && local->sa_family != entry->ai_family) {
                error = EAFNOSUPPORT;
                continue;
            }
            descriptor = socket(entry->ai_family, type, entry->ai_protocol);
            if (descriptor < 0) {
                error = errno;
                continue;
            }
            error = ConfigureSocket(descriptor, parameters);
            if (!error && local && bind(descriptor, local, local->sa_len) < 0)
                error = errno;
            if (!error)
                error = [self connectSocket:descriptor address:entry->ai_addr deadline:deadline];
            if (!error && secure)
                error = [self handshakeSocket:descriptor deadline:deadline context:&tls];
            if (!error)
                break;
            close(descriptor);
            descriptor = -1;
        }
    }
    if (resolved)
        freeaddrinfo(resolved);
    @synchronized (self) {
        if (_state == nw_connection_state_preparing) {
            _socket = descriptor;
            _tls = tls;
            _tlsMetadata = tls ? pd_sec_protocol_metadata_create(tls) : NULL;
            tls = NULL;
            descriptor = -1;
            [self transition:error ? nw_connection_state_failed : nw_connection_state_ready error:error];
        }
    }
    if (descriptor >= 0)
        close(descriptor);
    if (tls)
        CFRelease(tls);
}

- (void)start
{
    @synchronized (self) {
        if (_state != nw_connection_state_invalid || !_queue)
            return;
        [self transition:nw_connection_state_preparing error:0];
        if (_socket >= 0) {
            [self transition:nw_connection_state_ready error:0];
            return;
        }
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            @autoreleasepool { [self connectEndpoint]; }
        });
    }
}

- (void)adoptAcceptedSocket:(int)descriptor
{
    _socket = descriptor;
}

- (void)cancel
{
    @synchronized (self) {
        if (_state == nw_connection_state_cancelled)
            return;
        if (_socket >= 0) {
            shutdown(_socket, SHUT_RDWR);
            close(_socket);
            _socket = -1;
        }
        [self transition:nw_connection_state_cancelled error:0];
        [_handler release];
        _handler = nil;
    }
}

- (int)copySocketForIO:(int *)descriptor
{
    while (true) {
        @synchronized (self) {
            switch (_state) {
            case nw_connection_state_ready:
                *descriptor = fcntl(_socket, F_DUPFD_CLOEXEC, 0);
                return *descriptor < 0 ? errno : 0;
            case nw_connection_state_cancelled:
                return ECANCELED;
            case nw_connection_state_failed:
                return _connectionError;
            case nw_connection_state_preparing:
                break;
            default:
                return ENOTCONN;
            }
        }
        poll(NULL, 0, 10);
    }
}

- (int)waitForSocket:(int)descriptor events:(short)events
{
    struct pollfd poller = {.fd = descriptor, .events = events};
    while (true) {
        @synchronized (self) {
            if (_state == nw_connection_state_cancelled)
                return ECANCELED;
        }
        int ready = poll(&poller, 1, 100);
        if (ready > 0)
            return 0;
        if (ready < 0 && errno != EINTR)
            return errno;
    }
}

- (ssize_t)transferTLS:(void *)buffer size:(size_t)size writing:(bool)writing descriptor:(int)descriptor error:(int *)error
{
    size_t moved = 0;
    while (true) {
        short events;
        @synchronized (self) {
            if (_state == nw_connection_state_cancelled) {
                *error = ECANCELED;
                return -1;
            }
            _tlsIO.blockedOn = writing ? POLLOUT : POLLIN;
            OSStatus status = writing ? SSLWrite(_tls, buffer, size, &moved) :
                SSLRead(_tls, buffer, size, &moved);
            if (status == noErr || (!writing && status == errSSLClosedGraceful))
                return (ssize_t)moved;
            if (status != errSSLWouldBlock) {
                *error = writing && status == errSSLClosedGraceful ? EPIPE : EPROTO;
                return -1;
            }
            events = _tlsIO.blockedOn;
        }
        *error = [self waitForSocket:descriptor events:events];
        if (*error)
            return -1;
    }
}

- (void)sendContent:(dispatch_data_t)content closeWrite:(bool)closeWrite completion:(nw_connection_send_completion_t)completion
{
    @synchronized (self) {
        if (!_queue)
            return;
    }
    if (content)
        dispatch_retain(content);
    dispatch_async(_sendQueue, ^{
        int descriptor = -1;
        int code = [self copySocketForIO:&descriptor];
        bool datagram = parameters->transport->protocol == PDNetworkUDP;
        bool secure = !parameters->security->disabled;
        if (!code && secure && closeWrite)
            code = EOPNOTSUPP;
        if (!code && content) {
            const void *bytes = NULL;
            size_t size = 0;
            dispatch_data_t mapped = dispatch_data_create_map(content, &bytes, &size);
            if (!mapped)
                code = ENOMEM;
            for (size_t offset = 0; !code && (offset < size || (datagram && size == 0));) {
                const void *buffer = size ? (const char *)bytes + offset : NULL;
                ssize_t count = secure ? [self transferTLS:(void *)buffer size:size - offset writing:true descriptor:descriptor error:&code] :
                    send(descriptor, buffer, size - offset, MSG_NOSIGNAL);
                if (count >= 0) {
                    if (datagram) {
                        if ((size_t)count != size)
                            code = EMSGSIZE;
                        break;
                    }
                    if (count == 0) {
                        code = EPIPE;
                        break;
                    }
                    offset += (size_t)count;
                } else if (secure) {
                    break;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    code = [self waitForSocket:descriptor events:POLLOUT];
                } else if (errno != EINTR) {
                    code = errno;
                }
            }
            if (mapped)
                dispatch_release(mapped);
        }
        if (!code && closeWrite && !datagram && shutdown(descriptor, SHUT_WR) < 0)
            code = errno;
        if (descriptor >= 0)
            close(descriptor);
        if (content)
            dispatch_release(content);
        if (completion) {
            nw_error_t error = CopyError(code);
            dispatch_async(_queue, ^{ completion(error); });
            [error release];
        }
    });
}

- (void)receiveMinimum:(uint32_t)minimum maximum:(uint32_t)maximum completion:(nw_connection_receive_completion_t)completion
{
    @synchronized (self) {
        if (!_queue || !completion)
            return;
    }
    dispatch_async(_receiveQueue, ^{
        int descriptor = -1;
        int code = maximum && minimum <= maximum ? [self copySocketForIO:&descriptor] : EINVAL;
        bool datagram = parameters->transport->protocol == PDNetworkUDP;
        bool secure = !parameters->security->disabled;
        bool complete = false;
        size_t length = 0;
        char *bytes = code ? NULL : malloc(maximum);
        if (!code && !bytes)
            code = ENOMEM;
        while (!code) {
            ssize_t count = secure ? [self transferTLS:bytes + length size:maximum - length writing:false descriptor:descriptor error:&code] :
                recv(descriptor, bytes + length, maximum - length, 0);
            if (count >= 0) {
                length += (size_t)count;
                complete = datagram || count == 0;
                if (complete || length >= minimum)
                    break;
            } else if (secure) {
                break;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                code = [self waitForSocket:descriptor events:POLLIN];
            } else if (errno != EINTR) {
                code = errno;
            }
        }
        if (descriptor >= 0)
            close(descriptor);
        dispatch_data_t data = length ? dispatch_data_create(bytes, length, NULL, DISPATCH_DATA_DESTRUCTOR_FREE) : NULL;
        if (!data) {
            free(bytes);
            if (length && !code)
                code = ENOMEM;
        }
        nw_content_context_t context = datagram ? NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT :
            (complete ? NW_CONNECTION_FINAL_MESSAGE_CONTEXT : NW_CONNECTION_DEFAULT_STREAM_CONTEXT);
        @synchronized (self) {
            if (_state == nw_connection_state_cancelled) {
                code = ECANCELED;
                complete = false;
            }
            nw_error_t error = CopyError(code);
            dispatch_async(_queue, ^{
                completion(data, data || complete ? context : nil, complete, error);
                if (data)
                    dispatch_release(data);
            });
            [error release];
        }
    });
}

- (nw_path_t)copyCurrentPath
{
    @synchronized (self) {
        if (_state != nw_connection_state_ready)
            return nil;
        PDNetworkPath *path = [[PDNetworkPath alloc] init];
        if (path) {
            path->status = nw_path_status_satisfied;
            struct sockaddr_storage address;
            socklen_t size = sizeof(address);
            if (getsockname(_socket, (struct sockaddr *)&address, &size) == 0)
                path->localEndpoint = nw_endpoint_create_address((const struct sockaddr *)&address);
        }
        return path;
    }
}

- (nw_protocol_metadata_t)copyMetadataForDefinition:(nw_protocol_definition_t)definition
{
    @synchronized (self) {
        if (_state != nw_connection_state_ready || !definition)
            return nil;
        bool tls = definition->protocol == PDNetworkTLS;
        if (tls ? !_tlsMetadata : definition->protocol != parameters->transport->protocol)
            return nil;
        nw_protocol_metadata_t metadata = [[PDNetworkProtocolMetadata alloc] init];
        if (metadata) {
            metadata->definition = [definition retain];
            if (tls)
                metadata->securityMetadata = (sec_protocol_metadata_t)[(id)_tlsMetadata retain];
        }
        return metadata;
    }
}
@end

nw_connection_t nw_connection_create(nw_endpoint_t remote, nw_parameters_t options)
{
    if (!remote || !options)
        return nil;
    nw_connection_t connection = [[PDNetworkConnection alloc] init];
    if (connection) {
        connection->endpoint = [remote retain];
        connection->parameters = nw_parameters_copy(options);
        if (!connection->parameters) {
            [connection release];
            return nil;
        }
    }
    return connection;
}

void nw_connection_set_queue(nw_connection_t connection, dispatch_queue_t queue) { [connection setQueue:queue]; }
void nw_connection_set_state_changed_handler(nw_connection_t connection, nw_connection_state_changed_handler_t handler) { [connection setStateHandler:handler]; }
void nw_connection_start(nw_connection_t connection) { [connection start]; }
void nw_connection_cancel(nw_connection_t connection) { [connection cancel]; }
void nw_connection_receive(nw_connection_t connection, uint32_t minimum, uint32_t maximum, nw_connection_receive_completion_t completion)
{
    [connection receiveMinimum:minimum maximum:maximum completion:completion];
}

void nw_connection_send(nw_connection_t connection, dispatch_data_t content, nw_content_context_t context, bool complete, nw_connection_send_completion_t completion)
{
    bool closeWrite = complete && (context == NW_CONNECTION_DEFAULT_STREAM_CONTEXT || nw_content_context_get_is_final(context));
    [connection sendContent:content closeWrite:closeWrite completion:completion];
}
nw_endpoint_t nw_connection_copy_endpoint(nw_connection_t connection) { return connection ? [connection->endpoint retain] : nil; }
nw_path_t nw_connection_copy_current_path(nw_connection_t connection) { return [connection copyCurrentPath]; }
nw_protocol_metadata_t nw_connection_copy_protocol_metadata(nw_connection_t connection, nw_protocol_definition_t definition)
{
    return [connection copyMetadataForDefinition:definition];
}
nw_endpoint_t nw_path_copy_effective_local_endpoint(nw_path_t path) { return path ? [path->localEndpoint retain] : nil; }
int nw_error_get_error_code(nw_error_t error) { return error ? error->code : 0; }

@interface PDNetworkListener : NSObject {
@public
    nw_parameters_t parameters;
@private
    dispatch_queue_t _queue;
    nw_listener_state_t _state;
    nw_listener_state_changed_handler_t _stateHandler;
    nw_listener_new_connection_handler_t _connectionHandler;
    uint16_t _port;
}
- (void)setQueue:(dispatch_queue_t)queue;
- (void)setStateHandler:(nw_listener_state_changed_handler_t)handler;
- (void)setConnectionHandler:(nw_listener_new_connection_handler_t)handler;
- (void)start;
- (void)cancel;
- (uint16_t)port;
@end

@implementation PDNetworkListener
- (void)dealloc
{
    if (_queue)
        dispatch_release(_queue);
    [_stateHandler release];
    [_connectionHandler release];
    [parameters release];
    [super dealloc];
}

- (void)setQueue:(dispatch_queue_t)queue
{
    @synchronized (self) {
        if (_state != nw_listener_state_invalid || !queue)
            return;
        dispatch_retain(queue);
        if (_queue)
            dispatch_release(_queue);
        _queue = queue;
    }
}

- (void)setStateHandler:(nw_listener_state_changed_handler_t)handler
{
    @synchronized (self) {
        if (_state == nw_listener_state_cancelled)
            return;
        nw_listener_state_changed_handler_t replacement = [handler copy];
        [_stateHandler release];
        _stateHandler = replacement;
    }
}

- (void)setConnectionHandler:(nw_listener_new_connection_handler_t)handler
{
    @synchronized (self) {
        if (_state == nw_listener_state_cancelled)
            return;
        nw_listener_new_connection_handler_t replacement = [handler copy];
        [_connectionHandler release];
        _connectionHandler = replacement;
    }
}

- (void)transition:(nw_listener_state_t)state error:(int)code
{
    _state = state;
    if (_queue && _stateHandler) {
        nw_listener_state_changed_handler_t handler = _stateHandler;
        nw_error_t error = CopyError(code);
        dispatch_async(_queue, ^{ handler(state, error); });
        [error release];
    }
}

- (bool)acceptConnection:(int)descriptor
{
    @synchronized (self) {
        if (_state != nw_listener_state_ready)
            return false;
        struct sockaddr_storage peer;
        socklen_t length = sizeof(peer);
        int accepted = accept(descriptor, (struct sockaddr *)&peer, &length);
        if (accepted < 0) {
            int code = errno;
            if (code != EAGAIN && code != EWOULDBLOCK && code != EINTR && code != ECONNABORTED) {
                [self transition:nw_listener_state_failed error:code];
                return false;
            }
            return true;
        }
        if (!_connectionHandler || ConfigureSocket(accepted, parameters)) {
            close(accepted);
            return true;
        }
        nw_endpoint_t endpoint = nw_endpoint_create_address((const struct sockaddr *)&peer);
        nw_connection_t connection = nw_connection_create(endpoint, parameters);
        [endpoint release];
        if (!connection) {
            close(accepted);
            return true;
        }
        [connection adoptAcceptedSocket:accepted];
        nw_listener_new_connection_handler_t handler = _connectionHandler;
        dispatch_async(_queue, ^{ handler(connection); });
        [connection release];
        return true;
    }
}

- (void)serveSocket:(int)descriptor
{
    struct pollfd poller = {.fd = descriptor, .events = POLLIN};
    while (true) {
        @synchronized (self) {
            if (_state != nw_listener_state_ready)
                break;
        }
        int ready = poll(&poller, 1, 100);
        if (ready > 0) {
            if (![self acceptConnection:descriptor])
                break;
        } else if (ready < 0 && errno != EINTR) {
            int code = errno;
            @synchronized (self) {
                if (_state == nw_listener_state_ready)
                    [self transition:nw_listener_state_failed error:code];
            }
            break;
        }
    }
    close(descriptor);
}

- (void)start
{
    @synchronized (self) {
        if (_state != nw_listener_state_invalid || !_queue)
            return;
        if (parameters->transport->protocol != PDNetworkTCP || !parameters->security->disabled) {
            [self transition:nw_listener_state_failed error:EPROTONOSUPPORT];
            return;
        }
        struct sockaddr_in any = {.sin_len = sizeof(any), .sin_family = AF_INET};
        const struct sockaddr *local = parameters->localEndpoint ? nw_endpoint_get_address(parameters->localEndpoint) :
            (const struct sockaddr *)&any;
        int descriptor = local ? socket(local->sa_family, SOCK_STREAM, 0) : -1;
        int code = !local ? EINVAL : (descriptor < 0 ? errno : ConfigureSocket(descriptor, parameters));
        if (!code && (bind(descriptor, local, local->sa_len) < 0 || listen(descriptor, SOMAXCONN) < 0))
            code = errno;
        struct sockaddr_storage address;
        socklen_t length = sizeof(address);
        if (!code && getsockname(descriptor, (struct sockaddr *)&address, &length) < 0)
            code = errno;
        if (code) {
            if (descriptor >= 0)
                close(descriptor);
            [self transition:nw_listener_state_failed error:code];
            return;
        }
        _port = address.ss_family == AF_INET6 ? ntohs(((struct sockaddr_in6 *)&address)->sin6_port) :
            ntohs(((struct sockaddr_in *)&address)->sin_port);
        [self transition:nw_listener_state_ready error:0];
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            @autoreleasepool { [self serveSocket:descriptor]; }
        });
    }
}

- (void)cancel
{
    @synchronized (self) {
        if (_state == nw_listener_state_cancelled)
            return;
        [self transition:nw_listener_state_cancelled error:0];
        [_stateHandler release];
        _stateHandler = nil;
        [_connectionHandler release];
        _connectionHandler = nil;
    }
}

- (uint16_t)port
{
    @synchronized (self) { return _port; }
}
@end

nw_listener_t nw_listener_create(nw_parameters_t parameters)
{
    nw_parameters_t copy = nw_parameters_copy(parameters);
    if (!copy)
        return nil;
    nw_listener_t listener = [[PDNetworkListener alloc] init];
    if (listener)
        listener->parameters = copy;
    else
        [copy release];
    return listener;
}

void nw_listener_set_queue(nw_listener_t listener, dispatch_queue_t queue) { [listener setQueue:queue]; }
void nw_listener_set_state_changed_handler(nw_listener_t listener, nw_listener_state_changed_handler_t handler) { [listener setStateHandler:handler]; }
void nw_listener_set_new_connection_handler(nw_listener_t listener, nw_listener_new_connection_handler_t handler) { [listener setConnectionHandler:handler]; }
void nw_listener_start(nw_listener_t listener) { [listener start]; }
void nw_listener_cancel(nw_listener_t listener) { [listener cancel]; }
uint16_t nw_listener_get_port(nw_listener_t listener) { return [listener port]; }


@interface NWObject : NSObject
@end
@implementation NWObject
@end

@interface NWPathMonitor : NWObject {
@public
    dispatch_queue_t queue;
    nw_path_monitor_update_handler_t update;
    void (^cancel)(void);
    BOOL cancelled;
}
@end
@implementation NWPathMonitor
- (void)dealloc
{
    if (queue)
        dispatch_release(queue);
    [update release];
    [cancel release];
    [super dealloc];
}
@end

@interface NWBrowser : NWObject {
@public
    dispatch_queue_t queue;
    void (^state)(int state, id error);
}
@end
@implementation NWBrowser
- (void)dealloc
{
    if (queue)
        dispatch_release(queue);
    [state release];
    [super dealloc];
}
@end

nw_path_monitor_t nw_path_monitor_create(void)
{
    return [[NWPathMonitor alloc] init];
}

void nw_path_monitor_set_queue(NWPathMonitor *m, dispatch_queue_t q)
{
    dispatch_retain(q);
    if (m->queue)
        dispatch_release(m->queue);
    m->queue = q;
}

void nw_path_monitor_set_update_handler(NWPathMonitor *m, nw_path_monitor_update_handler_t handler)
{
    [m->update release];
    m->update = [handler copy];
}

// one update with the current path
void nw_path_monitor_start(NWPathMonitor *m)
{
    [m retain];
    dispatch_async(m->queue ? m->queue : dispatch_get_main_queue(), ^{
        if (!m->cancelled && m->update) {
            PDNetworkPath *p = [[PDNetworkPath alloc] init];
            m->update(p);
            [p release];
        }
        [m release];
    });
}

void nw_path_monitor_set_cancel_handler(NWPathMonitor *m, void (^handler)(void))
{
    [m->cancel release];
    m->cancel = [handler copy];
}

// the cancel handler runs once on the monitor's queue
void nw_path_monitor_cancel(NWPathMonitor *m)
{
    if (m->cancelled)
        return;
    m->cancelled = YES;
    if (m->cancel) {
        [m retain];
        dispatch_async(m->queue ? m->queue : dispatch_get_main_queue(), ^{
            m->cancel();
            [m release];
        });
    }
}

// nw_path_status_satisfied is 1, unsatisfied 2
nw_path_status_t nw_path_get_status(PDNetworkPath *path)
{
    return path ? path->status : nw_path_status_invalid;
}

bool nw_path_enumerate_interfaces(PDNetworkPath *path, bool (^block)(nw_interface_t interface))
{
    if (!path || !block)
        return false;
    for (NWInterface *i in path->interfaces) {
        if (!block(i))
            break;
    }
    return true;
}

bool nw_path_uses_interface_type(PDNetworkPath *path, int type)
{
    if (!path)
        return false;
    for (NWInterface *i in path->interfaces) {
        if (i->type == type)
            return true;
    }
    return false;
}

int nw_interface_get_type(NWInterface *interface)
{
    return interface ? interface->type : kNWInterfaceOther;
}

const char *nw_interface_get_name(NWInterface *interface)
{
    return interface ? interface->name : "";
}

id nw_browse_descriptor_create_bonjour_service(const char *type, const char *domain)
{
    return [[NWObject alloc] init];
}

id nw_browser_create(id descriptor, id parameters)
{
    return [[NWBrowser alloc] init];
}

void nw_browser_set_queue(NWBrowser *b, dispatch_queue_t q)
{
    dispatch_retain(q);
    if (b->queue)
        dispatch_release(b->queue);
    b->queue = q;
}

void nw_browser_set_state_changed_handler(NWBrowser *b, void (^handler)(int state, id error))
{
    [b->state release];
    b->state = [handler copy];
}

void nw_browser_set_browse_results_changed_handler(NWBrowser *b, void (^handler)(id old_result, id new_result, bool complete))
{
}

// nw_browser_state_ready, then no results ever arrive
void nw_browser_start(NWBrowser *b)
{
    [b retain];
    dispatch_async(b->queue ? b->queue : dispatch_get_main_queue(), ^{
        if (b->state)
            b->state(1, nil);
        [b release];
    });
}

void nw_browser_cancel(NWBrowser *b)
{
}

id nw_browse_result_copy_endpoint(id result)
{
    return nil;
}

uint64_t nw_browse_result_get_changes(id old_result, id new_result)
{
    return 0;
}

const char *nw_endpoint_get_bonjour_service_name(id endpoint)
{
    return NULL;
}

// no interface here is metered or in a low data mode
bool nw_path_is_expensive(PDNetworkPath *path)
{
    return false;
}

bool nw_path_is_constrained(PDNetworkPath *path)
{
    return false;
}
