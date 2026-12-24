// NetworkExtension.m - VPN configurations, on a system with no VPN service to save them to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// an app can build a configuration, loading finds none, and saving or connecting fails
#import "NetworkExtension.h"
#import <objc/runtime.h>

NSString *const NEVPNErrorDomain = @"NEVPNErrorDomain";
NSString *const NEVPNStatusDidChangeNotification = @"NEVPNStatusDidChangeNotification";
NSString *const NEVPNConfigurationChangeNotification = @"NEVPNConfigurationChangeNotification";

static NSError *PDNoVPN(NEVPNError code)
{
    return [NSError errorWithDomain:NEVPNErrorDomain code:code
                           userInfo:@{ NSLocalizedDescriptionKey : @"This system has no VPN service." }];
}


// copies every ivar of the classes of this framework
static id PDCopy(id from)
{
    id to = [[[from class] alloc] init];

    for (Class cls = [from class]; cls != Nil && cls != [NSObject class]; cls = class_getSuperclass(cls)) {
        unsigned count = 0;
        Ivar *ivars = class_copyIvarList(cls, &count);

        for (unsigned i = 0; i < count; i++) {
            const char *type = ivar_getTypeEncoding(ivars[i]);
            ptrdiff_t offset = ivar_getOffset(ivars[i]);
            NSUInteger size;

            if (type[0] == '@') {
                id value = object_getIvar(from, ivars[i]), old = object_getIvar(to, ivars[i]);
                object_setIvar(to, ivars[i], [value copy]);
                [old release];
                continue;
            }
            NSGetSizeAndAlignment(type, &size, NULL);
            memcpy((char *)to + offset, (char *)from + offset, size);
        }
        free(ivars);
    }
    return to;
}

static void PDRelease(id object, Class cls)
{
    unsigned count = 0;
    Ivar *ivars = class_copyIvarList(cls, &count);

    for (unsigned i = 0; i < count; i++)
        if (ivar_getTypeEncoding(ivars[i])[0] == '@')
            [object_getIvar(object, ivars[i]) release];
    free(ivars);
}

#define VALUE_CLASS(name)                                                                                              \
    -(id)copyWithZone : (NSZone *)zone { return PDCopy(self); }                                                        \
    -(void)dealloc                                                                                                     \
    {                                                                                                                  \
        PDRelease(self, [name class]);                                                                                 \
        [super dealloc];                                                                                               \
    }

@implementation NEProxyServer
- (instancetype)initWithAddress:(NSString *)address port:(NSInteger)port
{
    if ((self = [super init]) != nil) {
        _address = [address copy];
        _port = port;
    }
    return self;
}
VALUE_CLASS(NEProxyServer)
@end

@implementation NEProxySettings
VALUE_CLASS(NEProxySettings)
@end

@implementation NEOnDemandRule
- (NEOnDemandRuleAction)action { return 0; }
VALUE_CLASS(NEOnDemandRule)
@end
@implementation NEOnDemandRuleConnect
- (NEOnDemandRuleAction)action { return NEOnDemandRuleActionConnect; }
@end
@implementation NEOnDemandRuleDisconnect
- (NEOnDemandRuleAction)action { return NEOnDemandRuleActionDisconnect; }
@end
@implementation NEOnDemandRuleIgnore
- (NEOnDemandRuleAction)action { return NEOnDemandRuleActionIgnore; }
@end

@implementation NEVPNProtocol
VALUE_CLASS(NEVPNProtocol)
@end

@implementation NEVPNProtocolIPSec
- (void)dealloc
{
    PDRelease(self, [NEVPNProtocolIPSec class]);
    [super dealloc];
}
@end

@implementation NEVPNIKEv2SecurityAssociationParameters
- (id)copyWithZone:(NSZone *)zone { return PDCopy(self); }
@end

@implementation NEVPNProtocolIKEv2
- (instancetype)init
{
    if ((self = [super init]) != nil) {
        _IKESecurityAssociationParameters = [[NEVPNIKEv2SecurityAssociationParameters alloc] init];
        _childSecurityAssociationParameters = [[NEVPNIKEv2SecurityAssociationParameters alloc] init];
    }
    return self;
}
- (void)dealloc
{
    PDRelease(self, [NEVPNProtocolIKEv2 class]);
    [super dealloc];
}
@end

@implementation NEVPNConnection {
    NEVPNManager *_owner;
}

- (instancetype)_initWithManager:(NEVPNManager *)manager
{
    if ((self = [super init]) != nil)
        _owner = manager;
    return self;
}

// the status of a VPN that is not configured
- (NEVPNStatus)status { return NEVPNStatusInvalid; }
- (NSDate *)connectedDate { return nil; }
- (NEVPNManager *)manager { return _owner; }

- (BOOL)startVPNTunnelAndReturnError:(NSError **)error { return [self startVPNTunnelWithOptions:nil andReturnError:error]; }

- (BOOL)startVPNTunnelWithOptions:(NSDictionary *)options andReturnError:(NSError **)error
{
    if (error != NULL)
        *error = PDNoVPN(NEVPNErrorConfigurationInvalid);
    return NO;
}

- (void)stopVPNTunnel { }

- (void)fetchLastDisconnectErrorWithCompletionHandler:(void (^)(NSError *error))handler
{
    dispatch_async(dispatch_get_main_queue(), ^{ handler(nil); });
}

@end

@implementation NEVPNManager

+ (NEVPNManager *)sharedManager
{
    static NEVPNManager *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ shared = [[NEVPNManager alloc] init]; });
    return shared;
}

- (instancetype)init
{
    if ((self = [super init]) != nil)
        _connection = [[NEVPNConnection alloc] _initWithManager:self];
    return self;
}

- (void)dealloc
{
    PDRelease(self, [NEVPNManager class]);
    [super dealloc];
}

static void PDFinish(void (^handler)(NSError *), NSError *error)
{
    if (handler != nil)
        dispatch_async(dispatch_get_main_queue(), ^{ handler(error); });
}

// a configuration that does not exist is documented to load without an error
- (void)loadFromPreferencesWithCompletionHandler:(void (^)(NSError *error))handler { PDFinish(handler, nil); }
- (void)saveToPreferencesWithCompletionHandler:(void (^)(NSError *error))handler { PDFinish(handler, PDNoVPN(NEVPNErrorConfigurationReadWriteFailed)); }
- (void)removeFromPreferencesWithCompletionHandler:(void (^)(NSError *error))handler { PDFinish(handler, PDNoVPN(NEVPNErrorConfigurationReadWriteFailed)); }
- (void)setAuthorization:(void *)authorization { }
- (NEVPNProtocol *)protocol { return [self protocolConfiguration]; }
- (void)setProtocol:(NEVPNProtocol *)protocol { [self setProtocolConfiguration:protocol]; }

@end
