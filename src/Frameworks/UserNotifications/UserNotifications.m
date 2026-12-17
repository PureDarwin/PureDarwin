#define USERNOTIFICATIONS_INSIDE_BUILD 1
// UserNotifications.m - user notifications with no notification service to show them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// authorization is denied, as when a user turns notifications off, and requests are refused

#import "UserNotifications.h"

NSString * const UNErrorDomain = @"UNErrorDomain";
NSString * const UNNotificationDefaultActionIdentifier = @"com.apple.UNNotificationDefaultActionIdentifier";
NSString * const UNNotificationDismissActionIdentifier = @"com.apple.UNNotificationDismissActionIdentifier";

static NSError *notAllowed(void) {
    return [NSError errorWithDomain:UNErrorDomain code:UNErrorCodeNotificationsNotAllowed
                           userInfo:@{ NSLocalizedDescriptionKey: @"Notifications are not allowed for this application" }];
}

// completion handlers run on a background queue, as the real framework's do
static void later(void (^block)(void)) {
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), block);
}

@implementation UNNotificationSound {
    NSString *_name;
}

+ (UNNotificationSound *)defaultSound {
    return [[[self alloc] init] autorelease];
}

+ (instancetype)soundNamed:(NSString *)name {
    UNNotificationSound *sound = [[[self alloc] init] autorelease];
    sound->_name = [name copy];
    return sound;
}

- (void)dealloc {
    [_name release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

@end

@interface UNNotificationContent () {
@protected
    NSString *_title, *_subtitle, *_body, *_threadIdentifier, *_categoryIdentifier;
    NSNumber *_badge;
    UNNotificationSound *_sound;
    NSDictionary *_userInfo;
    NSArray *_attachments;
    double _relevanceScore;
}
@end

@implementation UNNotificationContent

- (void)dealloc {
    [_title release];
    [_subtitle release];
    [_body release];
    [_threadIdentifier release];
    [_categoryIdentifier release];
    [_badge release];
    [_sound release];
    [_userInfo release];
    [_attachments release];
    [super dealloc];
}

- (id)_copyAsClass:(Class)class {
    UNNotificationContent *copy = [[class alloc] init];

    copy->_title = [_title copy];
    copy->_subtitle = [_subtitle copy];
    copy->_body = [_body copy];
    copy->_threadIdentifier = [_threadIdentifier copy];
    copy->_categoryIdentifier = [_categoryIdentifier copy];
    copy->_badge = [_badge copy];
    copy->_sound = [_sound copy];
    copy->_userInfo = [_userInfo copy];
    copy->_attachments = [_attachments copy];
    copy->_relevanceScore = _relevanceScore;
    return copy;
}

- (id)copyWithZone:(NSZone *)zone {
    return [self _copyAsClass:[UNNotificationContent class]];
}

- (id)mutableCopyWithZone:(NSZone *)zone {
    return [self _copyAsClass:[UNMutableNotificationContent class]];
}

- (NSString *)title { return _title ? _title : @""; }
- (NSString *)subtitle { return _subtitle ? _subtitle : @""; }
- (NSString *)body { return _body ? _body : @""; }
- (NSNumber *)badge { return _badge; }
- (UNNotificationSound *)sound { return _sound; }
- (NSDictionary *)userInfo { return _userInfo ? _userInfo : @{}; }
- (NSString *)threadIdentifier { return _threadIdentifier ? _threadIdentifier : @""; }
- (NSString *)categoryIdentifier { return _categoryIdentifier ? _categoryIdentifier : @""; }
- (NSArray *)attachments { return _attachments ? _attachments : @[]; }
- (double)relevanceScore { return _relevanceScore; }

// a communication notification on macOS takes its sender and conversation from the provider,
// nothing shows them here so the content comes back as it was
- (UNNotificationContent *)contentByUpdatingWithProvider:(id)provider error:(NSError **)error {
    if (error)
        *error = nil;
    return [[self copy] autorelease];
}

@end

#define SETTER(name, ivar, type) - (void)name:(type)value { type old = ivar; ivar = [value copy]; [old release]; }

@implementation UNMutableNotificationContent
@dynamic title, subtitle, body, badge, sound, userInfo, threadIdentifier, categoryIdentifier;
SETTER(setTitle, _title, NSString *)
SETTER(setSubtitle, _subtitle, NSString *)
SETTER(setBody, _body, NSString *)
SETTER(setBadge, _badge, NSNumber *)
SETTER(setSound, _sound, UNNotificationSound *)
SETTER(setUserInfo, _userInfo, NSDictionary *)
SETTER(setThreadIdentifier, _threadIdentifier, NSString *)
SETTER(setCategoryIdentifier, _categoryIdentifier, NSString *)
SETTER(setAttachments, _attachments, NSArray *)
- (void)setRelevanceScore:(double)score { _relevanceScore = score; }
@end

@implementation UNNotificationTrigger
- (BOOL)repeats { return NO; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
@end

@implementation UNTimeIntervalNotificationTrigger {
    NSTimeInterval _interval;
    BOOL _repeats;
}

+ (instancetype)triggerWithTimeInterval:(NSTimeInterval)timeInterval repeats:(BOOL)repeats {
    UNTimeIntervalNotificationTrigger *trigger = [[[self alloc] init] autorelease];
    trigger->_interval = timeInterval;
    trigger->_repeats = repeats;
    return trigger;
}

- (NSTimeInterval)timeInterval { return _interval; }
- (BOOL)repeats { return _repeats; }

@end

@implementation UNNotificationRequest {
    NSString *_identifier;
    UNNotificationContent *_content;
    UNNotificationTrigger *_trigger;
}

+ (instancetype)requestWithIdentifier:(NSString *)identifier content:(UNNotificationContent *)content trigger:(UNNotificationTrigger *)trigger {
    UNNotificationRequest *request = [[[self alloc] init] autorelease];
    request->_identifier = [identifier copy];
    request->_content = [content copy];
    request->_trigger = [trigger copy];
    return request;
}

- (void)dealloc {
    [_identifier release];
    [_content release];
    [_trigger release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)identifier { return _identifier; }
- (UNNotificationContent *)content { return _content; }
- (UNNotificationTrigger *)trigger { return _trigger; }

@end

@implementation UNNotificationSettings
- (UNAuthorizationStatus)authorizationStatus { return UNAuthorizationStatusDenied; }
- (UNNotificationSetting)soundSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)badgeSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)alertSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)notificationCenterSetting { return UNNotificationSettingNotSupported; }
// nothing is shown here, so every other surface is unsupported too and alerts have no style
- (UNNotificationSetting)lockScreenSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)carPlaySetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)announcementSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)criticalAlertSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)timeSensitiveSetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)scheduledDeliverySetting { return UNNotificationSettingNotSupported; }
- (UNNotificationSetting)directMessagesSetting { return UNNotificationSettingNotSupported; }
- (NSInteger)alertStyle { return 0; }
- (NSInteger)showPreviewsSetting { return 2; }
- (BOOL)providesAppNotificationSettings { return NO; }
@end

@implementation UNUserNotificationCenter {
    id _delegate;
}

+ (UNUserNotificationCenter *)currentNotificationCenter {
    static UNUserNotificationCenter *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ shared = [[UNUserNotificationCenter alloc] init]; });
    return shared;
}

- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
- (BOOL)supportsContentExtensions { return NO; }

- (void)requestAuthorizationWithOptions:(UNAuthorizationOptions)options completionHandler:(void (^)(BOOL, NSError *))completionHandler {
    if (completionHandler == nil)
        return;
    void (^call)(BOOL, NSError *) = [completionHandler copy];
    later(^{ call(NO, notAllowed()); [call release]; });
}

- (void)getNotificationSettingsWithCompletionHandler:(void (^)(UNNotificationSettings *))completionHandler {
    if (completionHandler == nil)
        return;
    void (^call)(UNNotificationSettings *) = [completionHandler copy];
    later(^{ call([[[UNNotificationSettings alloc] init] autorelease]); [call release]; });
}

- (void)addNotificationRequest:(UNNotificationRequest *)request withCompletionHandler:(void (^)(NSError *))completionHandler {
    if (completionHandler == nil)
        return;
    void (^call)(NSError *) = [completionHandler copy];
    later(^{ call(notAllowed()); [call release]; });
}

- (void)getPendingNotificationRequestsWithCompletionHandler:(void (^)(NSArray *))completionHandler {
    if (completionHandler == nil)
        return;
    void (^call)(NSArray *) = [completionHandler copy];
    later(^{ call(@[]); [call release]; });
}

- (void)getDeliveredNotificationsWithCompletionHandler:(void (^)(NSArray *))completionHandler {
    [self getPendingNotificationRequestsWithCompletionHandler:completionHandler];
}

- (void)removePendingNotificationRequestsWithIdentifiers:(NSArray *)identifiers {}
- (void)removeAllPendingNotificationRequests {}
- (void)removeDeliveredNotificationsWithIdentifiers:(NSArray *)identifiers {}
- (void)removeAllDeliveredNotifications {}
- (void)setNotificationCategories:(NSSet *)categories {}

- (void)setBadgeCount:(NSInteger)newBadgeCount withCompletionHandler:(void (^)(NSError *))completionHandler {
    [self addNotificationRequest:nil withCompletionHandler:completionHandler];
}

@end

// actions, categories and attachments callers describe their notifications with, kept as given
NSString *const UNNotificationAttachmentOptionsTypeHintKey = @"UNNotificationAttachmentOptionsTypeHintKey";
NSString *const UNNotificationAttachmentOptionsThumbnailHiddenKey = @"UNNotificationAttachmentOptionsThumbnailHiddenKey";
NSString *const UNNotificationAttachmentOptionsThumbnailClippingRectKey = @"UNNotificationAttachmentOptionsThumbnailClippingRectKey";
NSString *const UNNotificationAttachmentOptionsThumbnailTimeKey = @"UNNotificationAttachmentOptionsThumbnailTimeKey";

// a message's formatted text tied to the message intent it came from (macOS 15), kept as given
@interface UNNotificationAttributedMessageContext : NSObject {
    id _sendMessageIntent;
    NSAttributedString *_attributedContent;
}
@end

@implementation UNNotificationAttributedMessageContext

+ (instancetype)contextWithSendMessageIntent:(id)intent attributedContent:(NSAttributedString *)content
{
    UNNotificationAttributedMessageContext *context = [[[self alloc] init] autorelease];

    context->_sendMessageIntent = [intent retain];
    context->_attributedContent = [content copy];
    return context;
}

- (void)dealloc
{
    [_sendMessageIntent release];
    [_attributedContent release];
    [super dealloc];
}

- (id)sendMessageIntent { return _sendMessageIntent; }
- (NSAttributedString *)attributedContent { return _attributedContent; }

@end

@interface UNNotificationAction : NSObject <NSCopying> {
@protected
    NSString *_identifier, *_title;
    NSUInteger _options;
}
@end

@implementation UNNotificationAction
+ (instancetype)actionWithIdentifier:(NSString *)identifier title:(NSString *)title options:(NSUInteger)options
{
    UNNotificationAction *a = [[[self alloc] init] autorelease];
    a->_identifier = [identifier copy];
    a->_title = [title copy];
    a->_options = options;
    return a;
}
+ (instancetype)actionWithIdentifier:(NSString *)identifier title:(NSString *)title options:(NSUInteger)options icon:(id)icon
{
    return [self actionWithIdentifier:identifier title:title options:options];
}
- (void)dealloc { [_identifier release]; [_title release]; [super dealloc]; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)identifier { return _identifier; }
- (NSString *)title { return _title; }
- (NSUInteger)options { return _options; }
@end

@interface UNTextInputNotificationAction : UNNotificationAction {
    NSString *_buttonTitle, *_placeholder;
}
@end

@implementation UNTextInputNotificationAction
+ (instancetype)actionWithIdentifier:(NSString *)identifier title:(NSString *)title options:(NSUInteger)options
                textInputButtonTitle:(NSString *)buttonTitle textInputPlaceholder:(NSString *)placeholder
{
    UNTextInputNotificationAction *a = [self actionWithIdentifier:identifier title:title options:options];
    a->_buttonTitle = [buttonTitle copy];
    a->_placeholder = [placeholder copy];
    return a;
}
- (void)dealloc { [_buttonTitle release]; [_placeholder release]; [super dealloc]; }
- (NSString *)textInputButtonTitle { return _buttonTitle; }
- (NSString *)textInputPlaceholder { return _placeholder; }
@end

@interface UNNotificationCategory : NSObject <NSCopying> {
    NSString *_identifier;
    NSArray *_actions, *_intents;
    NSUInteger _options;
}
@end

@implementation UNNotificationCategory
+ (instancetype)categoryWithIdentifier:(NSString *)identifier actions:(NSArray *)actions intentIdentifiers:(NSArray *)intents
                               options:(NSUInteger)options
{
    UNNotificationCategory *c = [[[self alloc] init] autorelease];
    c->_identifier = [identifier copy];
    c->_actions = [actions copy];
    c->_intents = [intents copy];
    c->_options = options;
    return c;
}
+ (instancetype)categoryWithIdentifier:(NSString *)identifier actions:(NSArray *)actions intentIdentifiers:(NSArray *)intents
         hiddenPreviewsBodyPlaceholder:(NSString *)placeholder options:(NSUInteger)options
{
    return [self categoryWithIdentifier:identifier actions:actions intentIdentifiers:intents options:options];
}
- (void)dealloc { [_identifier release]; [_actions release]; [_intents release]; [super dealloc]; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)identifier { return _identifier; }
- (NSArray *)actions { return _actions; }
- (NSArray *)intentIdentifiers { return _intents; }
- (NSUInteger)options { return _options; }
- (NSUInteger)hash { return [_identifier hash]; }
- (BOOL)isEqual:(id)o { return [o isKindOfClass:[UNNotificationCategory class]] && [_identifier isEqual:[o identifier]]; }
@end

@interface UNNotificationAttachment : NSObject <NSCopying> {
    NSString *_identifier;
    NSURL *_URL;
}
@end

@implementation UNNotificationAttachment
+ (instancetype)attachmentWithIdentifier:(NSString *)identifier URL:(NSURL *)URL options:(NSDictionary *)options error:(NSError **)error
{
    if (URL == nil || ![URL isFileURL]) {
        if (error)
            *error = [NSError errorWithDomain:UNErrorDomain code:100 userInfo:nil];
        return nil;
    }
    UNNotificationAttachment *a = [[[self alloc] init] autorelease];
    a->_identifier = [identifier copy];
    a->_URL = [URL copy];
    return a;
}
- (void)dealloc { [_identifier release]; [_URL release]; [super dealloc]; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)identifier { return _identifier; }
- (NSURL *)URL { return _URL; }
- (NSString *)type { return @"public.data"; }
@end

// responses only come from a notification center that shows notifications, none are made here
@interface UNNotificationResponse : NSObject
@end
@implementation UNNotificationResponse
- (id)notification { return nil; }
- (NSString *)actionIdentifier { return nil; }
@end

@interface UNTextInputNotificationResponse : UNNotificationResponse
@end
@implementation UNTextInputNotificationResponse
- (NSString *)userText { return nil; }
@end

@interface UNNotification : NSObject <NSCopying>
@end
@implementation UNNotification
- (id)copyWithZone:(NSZone *)zone { (void)zone; return [self retain]; }
- (NSDate *)date { return [NSDate date]; }
- (UNNotificationRequest *)request { return nil; }
@end

@implementation UNNotificationContent (PDAdditions)
- (NSArray *)attachments { return @[]; }
- (UNNotificationInterruptionLevel)interruptionLevel { return UNNotificationInterruptionLevelActive; }
@end

@implementation UNMutableNotificationContent (PDAdditions)
- (void)setAttachments:(NSArray *)attachments { (void)attachments; }
- (void)setInterruptionLevel:(UNNotificationInterruptionLevel)level { (void)level; }
@end
