// pd_sec_protocol.m - sec_protocol options, metadata and identities over SecureTransport
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#include <Security/SecProtocolOptions.h>
#include <string.h>

#include "../apple/OSX/libsecurity_ssl/lib/SecureTransport.h"

@interface PDHandshakeMetadata : NSObject {
@public
    char *negotiatedProtocol;
}
@end

@implementation PDHandshakeMetadata
- (void)dealloc
{
    free(negotiatedProtocol);
    [super dealloc];
}
@end

static sec_protocol_metadata_t CopyHandshakeMetadata(SSLContextRef context)
{
    CFArrayRef protocols = NULL;
    if (SSLCopyALPNProtocols(context, &protocols) != noErr)
        return NULL;
    PDHandshakeMetadata *metadata = [[PDHandshakeMetadata alloc] init];
    if (metadata && protocols && CFArrayGetCount(protocols)) {
        char protocol[256];
        if (CFStringGetCString(CFArrayGetValueAtIndex(protocols, 0), protocol, sizeof(protocol), kCFStringEncodingUTF8))
            metadata->negotiatedProtocol = strdup(protocol);
    }
    if (protocols)
        CFRelease(protocols);
    return (sec_protocol_metadata_t)metadata;
}

sec_protocol_metadata_t pd_sec_protocol_metadata_create(SSLContextRef context)
{
    SSLSessionState state;
    return SSLGetSessionState(context, &state) == noErr && state == kSSLConnected ?
        CopyHandshakeMetadata(context) : NULL;
}

const char *sec_protocol_metadata_get_negotiated_protocol(sec_protocol_metadata_t metadata)
{
    PDHandshakeMetadata *object = (PDHandshakeMetadata *)metadata;
    return object ? object->negotiatedProtocol : NULL;
}

@interface PDProtocolIdentity : NSObject {
@public
    SecIdentityRef identity;
}
@end

@interface PDProtocolTrust : NSObject {
@public
    SecTrustRef trust;
}
@end

@implementation PDProtocolTrust
- (void)dealloc
{
    if (trust)
        CFRelease(trust);
    [super dealloc];
}
@end

sec_trust_t sec_trust_create(SecTrustRef trust)
{
    if (!trust || CFGetTypeID(trust) != SecTrustGetTypeID())
        return NULL;
    PDProtocolTrust *object = [[PDProtocolTrust alloc] init];
    if (object)
        object->trust = (SecTrustRef)CFRetain(trust);
    return (sec_trust_t)object;
}

SecTrustRef sec_trust_copy_ref(sec_trust_t trust)
{
    PDProtocolTrust *object = (PDProtocolTrust *)trust;
    return object ? (SecTrustRef)CFRetain(object->trust) : NULL;
}

@interface PDPeerVerification : NSObject {
@public
    dispatch_semaphore_t done;
    bool accepted;
    bool completed;
}
@end

@implementation PDPeerVerification
- (instancetype)init
{
    self = [super init];
    if (self)
        done = dispatch_semaphore_create(0);
    return self;
}

- (void)dealloc
{
    if (done)
        dispatch_release(done);
    [super dealloc];
}
@end

@implementation PDProtocolIdentity
- (void)dealloc
{
    if (identity)
        CFRelease(identity);
    [super dealloc];
}
@end

sec_identity_t sec_identity_create(SecIdentityRef identity)
{
    if (!identity || CFGetTypeID(identity) != SecIdentityGetTypeID())
        return NULL;
    PDProtocolIdentity *object = [[PDProtocolIdentity alloc] init];
    if (object)
        object->identity = (SecIdentityRef)CFRetain(identity);
    return (sec_identity_t)object;
}

SecIdentityRef sec_identity_copy_ref(sec_identity_t identity)
{
    PDProtocolIdentity *object = (PDProtocolIdentity *)identity;
    return object ? (SecIdentityRef)CFRetain(object->identity) : NULL;
}

@interface PDHandshakeOptions : NSObject {
@public
    char *serverName;
    NSMutableArray *applicationProtocols;
    tls_protocol_version_t minimumVersion;
    bool peerAuthenticationRequired;
    id localIdentity;
    sec_protocol_verify_t verify;
    dispatch_queue_t verifyQueue;
}
@end

@implementation PDHandshakeOptions
- (instancetype)init
{
    self = [super init];
    if (self) {
        applicationProtocols = [[NSMutableArray alloc] init];
        peerAuthenticationRequired = true;
    }
    return self;
}

- (void)dealloc
{
    free(serverName);
    [applicationProtocols release];
    [localIdentity release];
    [verify release];
    if (verifyQueue)
        dispatch_release(verifyQueue);
    [super dealloc];
}
@end

sec_protocol_options_t pd_sec_protocol_options_create(void)
{
    return (sec_protocol_options_t)[[PDHandshakeOptions alloc] init];
}

sec_protocol_options_t pd_sec_protocol_options_copy(sec_protocol_options_t options)
{
    PDHandshakeOptions *source = (PDHandshakeOptions *)options;
    PDHandshakeOptions *copy = [[PDHandshakeOptions alloc] init];
    if (!source || !copy)
        return (sec_protocol_options_t)copy;
    @synchronized (source) {
        if (source->serverName) {
            copy->serverName = strdup(source->serverName);
            if (!copy->serverName) {
                [copy release];
                return NULL;
            }
        }
        [copy->applicationProtocols addObjectsFromArray:source->applicationProtocols];
        copy->minimumVersion = source->minimumVersion;
        copy->peerAuthenticationRequired = source->peerAuthenticationRequired;
        copy->localIdentity = [source->localIdentity retain];
        copy->verify = [source->verify copy];
        copy->verifyQueue = source->verifyQueue;
        if (copy->verifyQueue)
            dispatch_retain(copy->verifyQueue);
    }
    return (sec_protocol_options_t)copy;
}

OSStatus pd_sec_protocol_options_apply(sec_protocol_options_t options, SSLContextRef context, const char *host)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (!config || !context)
        return errSecParam;
    @synchronized (config) {
        if (config->localIdentity || !config->peerAuthenticationRequired)
            return errSecUnimplemented;
        const char *server = config->serverName ? config->serverName : host;
        if (!server || !*server)
            return errSecParam;
        SSLProtocol minimum;
        switch (config->minimumVersion) {
        case 0:
        case tls_protocol_version_TLSv12: minimum = kTLSProtocol12; break;
        case tls_protocol_version_TLSv10: minimum = kTLSProtocol1; break;
        case tls_protocol_version_TLSv11: minimum = kTLSProtocol11; break;
        case tls_protocol_version_TLSv13: minimum = kTLSProtocol13; break;
        default: return errSecUnimplemented;
        }
        OSStatus status = SSLSetPeerDomainName(context, server, strlen(server));
        if (!status)
            status = SSLSetProtocolVersionMin(context, minimum);
        if (!status && config->verify)
            status = SSLSetSessionOption(context, kSSLSessionOptionBreakOnServerAuth, true);
        if (status || ![config->applicationProtocols count])
            return status;

        CFMutableArrayRef protocols = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
        if (!protocols)
            return errSecAllocate;
        for (NSUInteger index = 0; index < [config->applicationProtocols count]; ++index) {
            NSData *bytes = [config->applicationProtocols objectAtIndex:index];
            CFStringRef protocol = CFStringCreateWithBytes(NULL, [bytes bytes], [bytes length], kCFStringEncodingUTF8, false);
            if (!protocol) {
                status = errSecParam;
                break;
            }
            CFArrayAppendValue(protocols, protocol);
            CFRelease(protocol);
        }
        if (!status)
            status = SSLSetALPNProtocols(context, protocols);
        CFRelease(protocols);
        return status;
    }
}

OSStatus pd_sec_protocol_options_verify_peer(sec_protocol_options_t options, SSLContextRef context, uint64_t timeout)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (!config || !config->verify || !config->verifyQueue)
        return errSecParam;
    SecTrustRef trustRef = NULL;
    OSStatus status = SSLCopyPeerTrust(context, &trustRef);
    if (status || !trustRef)
        return status ? status : errSSLXCertChainInvalid;
    sec_trust_t trust = sec_trust_create(trustRef);
    CFRelease(trustRef);
    sec_protocol_metadata_t metadata = CopyHandshakeMetadata(context);
    PDPeerVerification *result = [[PDPeerVerification alloc] init];
    if (!trust || !metadata || !result || !result->done) {
        [(id)trust release];
        [(id)metadata release];
        [result release];
        return errSecAllocate;
    }
    id capturedMetadata = (id)metadata;
    id capturedTrust = (id)trust;
    dispatch_async(config->verifyQueue, ^{
        config->verify((sec_protocol_metadata_t)capturedMetadata, (sec_trust_t)capturedTrust, ^(bool accepted) {
            @synchronized (result) {
                if (result->completed)
                    return;
                result->completed = true;
                result->accepted = accepted;
                dispatch_semaphore_signal(result->done);
            }
        });
    });
    [(id)trust release];
    [(id)metadata release];
    if (dispatch_semaphore_wait(result->done, dispatch_time(DISPATCH_TIME_NOW, timeout > INT64_MAX ? INT64_MAX : (int64_t)timeout)))
        status = errSSLNetworkTimeout;
    else
        status = result->accepted ? noErr : errSSLXCertChainInvalid;
    [result release];
    return status;
}

void sec_protocol_options_set_tls_server_name(sec_protocol_options_t options, const char *name)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (!config || !name)
        return;
    char *replacement = strdup(name);
    if (!replacement)
        return;
    @synchronized (config) {
        free(config->serverName);
        config->serverName = replacement;
    }
}

void sec_protocol_options_add_tls_application_protocol(sec_protocol_options_t options, const char *name)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (!config || !name)
        return;
    size_t length = strlen(name);
    if (length == 0 || length > UINT8_MAX)
        return;
    NSData *protocol = [[NSData alloc] initWithBytes:name length:length];
    @synchronized (config) {
        if (protocol)
            [config->applicationProtocols addObject:protocol];
    }
    [protocol release];
}

void sec_protocol_options_set_min_tls_protocol_version(sec_protocol_options_t options, tls_protocol_version_t version)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (config)
        @synchronized (config) { config->minimumVersion = version; }
}

void sec_protocol_options_set_peer_authentication_required(sec_protocol_options_t options, bool required)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (config)
        @synchronized (config) { config->peerAuthenticationRequired = required; }
}

void sec_protocol_options_set_local_identity(sec_protocol_options_t options, sec_identity_t identity)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (config)
        @synchronized (config) {
            id replacement = [(id)identity retain];
            [config->localIdentity release];
            config->localIdentity = replacement;
        }
}

void sec_protocol_options_set_verify_block(sec_protocol_options_t options, sec_protocol_verify_t verify, dispatch_queue_t queue)
{
    PDHandshakeOptions *config = (PDHandshakeOptions *)options;
    if (config && (!verify || queue))
        @synchronized (config) {
            sec_protocol_verify_t replacement = [verify copy];
            if (queue)
                dispatch_retain(queue);
            [config->verify release];
            if (config->verifyQueue)
                dispatch_release(config->verifyQueue);
            config->verify = replacement;
            config->verifyQueue = queue;
        }
}

#undef sec_retain
#undef sec_release

void *sec_retain(void *object) { return [(id)object retain]; }
void sec_release(void *object) { [(id)object release]; }
