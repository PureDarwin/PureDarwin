// NetworkExtension.h - VPN configurations, on a system with no VPN service to save them to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@class NEVPNManager;

extern NSString *const NEVPNErrorDomain;
extern NSString *const NEVPNStatusDidChangeNotification;
extern NSString *const NEVPNConfigurationChangeNotification;

typedef NS_ENUM(NSInteger, NEVPNStatus) {
    NEVPNStatusInvalid = 0,
    NEVPNStatusDisconnected,
    NEVPNStatusConnecting,
    NEVPNStatusConnected,
    NEVPNStatusReasserting,
    NEVPNStatusDisconnecting,
};
typedef NS_ENUM(NSInteger, NEVPNError) {
    NEVPNErrorConfigurationInvalid = 1,
    NEVPNErrorConfigurationDisabled,
    NEVPNErrorConnectionFailed,
    NEVPNErrorConfigurationStale,
    NEVPNErrorConfigurationReadWriteFailed,
    NEVPNErrorConfigurationUnknown,
};
typedef NS_ENUM(NSInteger, NEOnDemandRuleAction) {
    NEOnDemandRuleActionConnect = 1,
    NEOnDemandRuleActionDisconnect,
    NEOnDemandRuleActionEvaluateConnection,
    NEOnDemandRuleActionIgnore,
};

@interface NEProxyServer : NSObject <NSCopying>
- (instancetype)initWithAddress:(NSString *)address port:(NSInteger)port;
@property(readonly) NSString *address;
@property(readonly) NSInteger port;
@property BOOL authenticationRequired;
@property(nullable, copy) NSString *username;
@property(nullable, copy) NSString *password;
@end

@interface NEProxySettings : NSObject <NSCopying>
@property BOOL autoProxyConfigurationEnabled;
@property(nullable, copy) NSURL *proxyAutoConfigurationURL;
@property(nullable, copy) NSString *proxyAutoConfigurationJavaScript;
@property BOOL HTTPEnabled;
@property(nullable, copy) NEProxyServer *HTTPServer;
@property BOOL HTTPSEnabled;
@property(nullable, copy) NEProxyServer *HTTPSServer;
@property BOOL excludeSimpleHostnames;
@property(nullable, copy) NSArray *exceptionList;
@property(nullable, copy) NSArray *matchDomains;
@end

@interface NEOnDemandRule : NSObject <NSCopying>
@property(readonly) NEOnDemandRuleAction action;
@property(nullable, copy) NSArray *DNSSearchDomainMatch;
@property(nullable, copy) NSArray *DNSServerAddressMatch;
@property NSInteger interfaceTypeMatch;
@property(nullable, copy) NSArray *SSIDMatch;
@property(nullable, copy) NSURL *probeURL;
@end
@interface NEOnDemandRuleConnect : NEOnDemandRule
@end
@interface NEOnDemandRuleDisconnect : NEOnDemandRule
@end
@interface NEOnDemandRuleIgnore : NEOnDemandRule
@end

@interface NEVPNProtocol : NSObject <NSCopying>
@property(nullable, copy) NSString *serverAddress;
@property(nullable, copy) NSString *username;
@property(nullable, copy) NSData *passwordReference;
@property(nullable, copy) NSData *identityReference;
@property(nullable, copy) NSData *identityData;
@property(nullable, copy) NSString *identityDataPassword;
@property BOOL disconnectOnSleep;
@property(nullable, copy) NEProxySettings *proxySettings;
@property BOOL includeAllNetworks;
@property BOOL excludeLocalNetworks;
@property BOOL enforceRoutes;
@end

@interface NEVPNProtocolIPSec : NEVPNProtocol
@property NSInteger authenticationMethod;
@property BOOL useExtendedAuthentication;
@property(nullable, copy) NSData *sharedSecretReference;
@property(nullable, copy) NSString *localIdentifier;
@property(nullable, copy) NSString *remoteIdentifier;
@end

@interface NEVPNIKEv2SecurityAssociationParameters : NSObject <NSCopying>
@property NSInteger encryptionAlgorithm;
@property NSInteger integrityAlgorithm;
@property NSInteger diffieHellmanGroup;
@property int lifetimeMinutes;
@end

@interface NEVPNProtocolIKEv2 : NEVPNProtocolIPSec
@property NSInteger deadPeerDetectionRate;
@property(nullable, copy) NSString *serverCertificateIssuerCommonName;
@property(nullable, copy) NSString *serverCertificateCommonName;
@property NSInteger certificateType;
@property BOOL useConfigurationAttributeInternalIPSubnet;
@property(readonly) NEVPNIKEv2SecurityAssociationParameters *IKESecurityAssociationParameters;
@property(readonly) NEVPNIKEv2SecurityAssociationParameters *childSecurityAssociationParameters;
@property BOOL disableMOBIKE;
@property BOOL disableRedirect;
@property BOOL enablePFS;
@property BOOL enableRevocationCheck;
@property BOOL strictRevocationCheck;
@property NSInteger minimumTLSVersion;
@property NSInteger maximumTLSVersion;
@property NSUInteger mtu;
@end

@interface NEVPNConnection : NSObject
@property(readonly) NEVPNStatus status;
@property(nullable, readonly) NSDate *connectedDate;
@property(readonly) NEVPNManager *manager;
- (BOOL)startVPNTunnelAndReturnError:(NSError **)error;
- (BOOL)startVPNTunnelWithOptions:(nullable NSDictionary *)options andReturnError:(NSError **)error;
- (void)stopVPNTunnel;
- (void)fetchLastDisconnectErrorWithCompletionHandler:(void (^)(NSError *_Nullable error))handler;
@end

@interface NEVPNManager : NSObject
+ (NEVPNManager *)sharedManager;
- (void)loadFromPreferencesWithCompletionHandler:(void (^)(NSError *_Nullable error))completionHandler;
- (void)saveToPreferencesWithCompletionHandler:(nullable void (^)(NSError *_Nullable error))completionHandler;
- (void)removeFromPreferencesWithCompletionHandler:(nullable void (^)(NSError *_Nullable error))completionHandler;
- (void)setAuthorization:(void *)authorization;
@property(nullable, copy) NSArray *onDemandRules;
@property(getter=isOnDemandEnabled) BOOL onDemandEnabled;
@property(nullable, copy) NSString *localizedDescription;
@property(nullable, strong) NEVPNProtocol *protocolConfiguration;
@property(nullable, strong) NEVPNProtocol *protocol;
@property(readonly) NEVPNConnection *connection;
@property(getter=isEnabled) BOOL enabled;
@end

NS_ASSUME_NONNULL_END
