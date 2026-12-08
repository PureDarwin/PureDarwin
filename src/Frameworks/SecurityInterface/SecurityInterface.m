// SecurityInterface.m - certificate panels with no certificate viewer: sheets end at once with the cancel return code
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

@interface SFCertificatePanel : NSObject
@end

@implementation SFCertificatePanel
+ (instancetype)sharedCertificatePanel { return [[[self alloc] init] autorelease]; }
- (NSInteger)runModalForCertificates:(NSArray *)certificates showGroup:(BOOL)showGroup { return NSModalResponseCancel; }
- (NSInteger)runModalForTrust:(id)trust showGroup:(BOOL)showGroup { return NSModalResponseCancel; }
- (void)beginSheetForWindow:(NSWindow *)window modalDelegate:(id)delegate didEndSelector:(SEL)sel contextInfo:(void *)info
               certificates:(NSArray *)certificates showGroup:(BOOL)showGroup
{
    if (delegate && sel) {
        void (*end)(id, SEL, id, NSInteger, void *) = (void *)[delegate methodForSelector:sel];
        end(delegate, sel, self, NSModalResponseCancel, info);
    }
}
- (void)beginSheetForWindow:(NSWindow *)window modalDelegate:(id)delegate didEndSelector:(SEL)sel contextInfo:(void *)info
                      trust:(id)trust showGroup:(BOOL)showGroup
{
    [self beginSheetForWindow:window modalDelegate:delegate didEndSelector:sel contextInfo:info certificates:nil showGroup:showGroup];
}
- (void)setDefaultButtonTitle:(NSString *)title { }
- (void)setAlternateButtonTitle:(NSString *)title { }
- (void)setInformativeText:(NSString *)text { }
- (void)setShowsHelp:(BOOL)shows { }
@end

@interface SFCertificateTrustPanel : SFCertificatePanel
@end

@implementation SFCertificateTrustPanel
+ (instancetype)sharedCertificateTrustPanel { return [[[self alloc] init] autorelease]; }
@end

// choosing an identity needs a panel this system does not have, so it ends at once with the cancel return code
@interface SFChooseIdentityPanel : NSPanel
@end

@implementation SFChooseIdentityPanel
+ (instancetype)sharedChooseIdentityPanel
{
    static SFChooseIdentityPanel *panel;
    if (panel == nil)
        panel = [[SFChooseIdentityPanel alloc] init];
    return panel;
}
- (NSInteger)runModalForIdentities:(NSArray *)identities message:(NSString *)message { return NSModalResponseCancel; }
- (void)beginSheetForWindow:(NSWindow *)window modalDelegate:(id)delegate didEndSelector:(SEL)sel contextInfo:(void *)info
                 identities:(NSArray *)identities message:(NSString *)message
{
    if (delegate && sel) {
        void (*end)(id, SEL, id, NSInteger, void *) = (void *)[delegate methodForSelector:sel];
        end(delegate, sel, self, NSModalResponseCancel, info);
    }
}
- (void)setDefaultButtonTitle:(NSString *)title { }
- (void)setAlternateButtonTitle:(NSString *)title { }
- (void)setInformativeText:(NSString *)text { }
- (void)setShowsHelp:(BOOL)shows { }
- (id)identity { return nil; }
@end
