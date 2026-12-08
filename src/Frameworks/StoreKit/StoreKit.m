// StoreKit.m - no store: payments can not be made and product requests fail
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@protocol SKRequestDelegateMethods
- (void)request:(id)request didFailWithError:(NSError *)error;
@end

NSString *const SKErrorDomain = @"SKErrorDomain";

@interface SKPaymentQueue : NSObject
@end
@implementation SKPaymentQueue
+ (instancetype)defaultQueue
{
    static SKPaymentQueue *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[SKPaymentQueue alloc] init]; });
    return shared;
}
+ (BOOL)canMakePayments { return NO; }
- (void)addPayment:(id)payment { }
- (void)addTransactionObserver:(id)observer { }
- (void)removeTransactionObserver:(id)observer { }
- (void)finishTransaction:(id)transaction { }
- (void)restoreCompletedTransactions { }
- (NSArray *)transactions { return @[]; }
- (id)storefront { return nil; }
@end

@interface SKPayment : NSObject
@end
@implementation SKPayment
@end

@interface SKMutablePayment : SKPayment
@end
@implementation SKMutablePayment
- (void)setProductIdentifier:(NSString *)identifier { }
- (void)setQuantity:(NSInteger)quantity { }
- (void)setApplicationUsername:(NSString *)name { }
@end

@interface SKProductsRequest : NSObject {
    id _delegate;
}
@end
@implementation SKProductsRequest
- (instancetype)initWithProductIdentifiers:(NSSet *)identifiers { return [self init]; }
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
- (void)start
{
    [self retain];
    dispatch_async(dispatch_get_main_queue(), ^{
        if ([_delegate respondsToSelector:@selector(request:didFailWithError:)])
            [_delegate request:self didFailWithError:[NSError errorWithDomain:SKErrorDomain code:0 userInfo:nil]];
        [self release];
    });
}
- (void)cancel { }
@end

// a payment discount only holds its fields, the store never takes the payment
@interface SKPaymentDiscount : NSObject
@end
@implementation SKPaymentDiscount {
    NSString *_identifier, *_keyIdentifier, *_signature;
    NSUUID *_nonce;
    NSNumber *_timestamp;
}
- (instancetype)initWithIdentifier:(NSString *)identifier keyIdentifier:(NSString *)keyIdentifier nonce:(NSUUID *)nonce
                         signature:(NSString *)signature timestamp:(NSNumber *)timestamp
{
    if ((self = [super init])) {
        _identifier = [identifier copy];
        _keyIdentifier = [keyIdentifier copy];
        _nonce = [nonce retain];
        _signature = [signature copy];
        _timestamp = [timestamp retain];
    }
    return self;
}
- (NSString *)identifier { return _identifier; }
- (NSString *)keyIdentifier { return _keyIdentifier; }
- (NSUUID *)nonce { return _nonce; }
- (NSString *)signature { return _signature; }
- (NSNumber *)timestamp { return _timestamp; }
- (void)dealloc
{
    [_identifier release];
    [_keyIdentifier release];
    [_nonce release];
    [_signature release];
    [_timestamp release];
    [super dealloc];
}
@end

// there is no store to review in, so the request is dropped as macOS drops one over its quota
@interface SKStoreReviewController : NSObject
@end
@implementation SKStoreReviewController
+ (void)requestReview { }
@end
