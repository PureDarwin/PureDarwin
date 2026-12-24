// Intents.m - the people, images and message intents apps build for notifications and donations, kept as data, there is no Siri to hand them to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

@interface INImage : NSObject <NSCopying> {
    NSData *_imageData;
    NSURL *_url;
}
@end

@implementation INImage

+ (instancetype)imageWithImageData:(NSData *)data
{
    INImage *image = [[[INImage alloc] init] autorelease];

    image->_imageData = [data copy];
    return image;
}

+ (instancetype)imageWithURL:(NSURL *)url
{
    INImage *image = [[[INImage alloc] init] autorelease];

    image->_url = [url copy];
    return image;
}

+ (instancetype)imageNamed:(NSString *)name
{
    return [[[INImage alloc] init] autorelease];
}

- (void)dealloc
{
    [_imageData release];
    [_url release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [self retain];
}

- (NSData *)_imageData { return _imageData; }
- (NSURL *)_URL { return _url; }

@end

@interface INPersonHandle : NSObject <NSCopying> {
    NSString *_value;
    NSInteger _type;
    NSString *_label;
}
@end

@implementation INPersonHandle

- (instancetype)initWithValue:(NSString *)value type:(NSInteger)type label:(NSString *)label
{
    if ((self = [super init])) {
        _value = [value copy];
        _type = type;
        _label = [label copy];
    }
    return self;
}

- (instancetype)initWithValue:(NSString *)value type:(NSInteger)type
{
    return [self initWithValue:value type:type label:nil];
}

- (void)dealloc
{
    [_value release];
    [_label release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)value { return _value; }
- (NSInteger)type { return _type; }
- (NSString *)label { return _label; }

@end

@interface INPerson : NSObject <NSCopying> {
    INPersonHandle *_personHandle;
    NSPersonNameComponents *_nameComponents;
    NSString *_displayName;
    INImage *_image;
    NSString *_contactIdentifier;
    NSString *_customIdentifier;
    BOOL _isMe;
}
@end

@implementation INPerson

- (instancetype)initWithPersonHandle:(INPersonHandle *)personHandle nameComponents:(NSPersonNameComponents *)nameComponents
                         displayName:(NSString *)displayName image:(INImage *)image
                   contactIdentifier:(NSString *)contactIdentifier customIdentifier:(NSString *)customIdentifier
{
    return [self initWithPersonHandle:personHandle nameComponents:nameComponents displayName:displayName image:image
                    contactIdentifier:contactIdentifier customIdentifier:customIdentifier isMe:NO];
}

- (instancetype)initWithPersonHandle:(INPersonHandle *)personHandle nameComponents:(NSPersonNameComponents *)nameComponents
                         displayName:(NSString *)displayName image:(INImage *)image
                   contactIdentifier:(NSString *)contactIdentifier customIdentifier:(NSString *)customIdentifier isMe:(BOOL)isMe
{
    if ((self = [super init])) {
        _personHandle = [personHandle retain];
        _nameComponents = [nameComponents copy];
        _displayName = [displayName copy];
        _image = [image retain];
        _contactIdentifier = [contactIdentifier copy];
        _customIdentifier = [customIdentifier copy];
        _isMe = isMe;
    }
    return self;
}

- (void)dealloc
{
    [_personHandle release];
    [_nameComponents release];
    [_displayName release];
    [_image release];
    [_contactIdentifier release];
    [_customIdentifier release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (INPersonHandle *)personHandle { return _personHandle; }
- (NSPersonNameComponents *)nameComponents { return _nameComponents; }
- (NSString *)displayName { return _displayName; }
- (INImage *)image { return _image; }
- (NSString *)contactIdentifier { return _contactIdentifier; }
- (NSString *)customIdentifier { return _customIdentifier; }
- (BOOL)isMe { return _isMe; }

@end

@interface INSpeakableString : NSObject <NSCopying> {
    NSString *_spokenPhrase;
    NSString *_identifier;
    NSString *_pronunciationHint;
}
@end

@implementation INSpeakableString

- (instancetype)initWithVocabularyIdentifier:(NSString *)identifier spokenPhrase:(NSString *)spokenPhrase
                           pronunciationHint:(NSString *)pronunciationHint
{
    if ((self = [super init])) {
        _identifier = [identifier copy];
        _spokenPhrase = [spokenPhrase copy];
        _pronunciationHint = [pronunciationHint copy];
    }
    return self;
}

- (instancetype)initWithSpokenPhrase:(NSString *)spokenPhrase
{
    return [self initWithVocabularyIdentifier:nil spokenPhrase:spokenPhrase pronunciationHint:nil];
}

- (void)dealloc
{
    [_spokenPhrase release];
    [_identifier release];
    [_pronunciationHint release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)spokenPhrase { return _spokenPhrase; }
- (NSString *)vocabularyIdentifier { return _identifier; }
- (NSString *)pronunciationHint { return _pronunciationHint; }

@end

// the base of every intent, an identifier and the image shown for a parameter
@interface INIntent : NSObject <NSCopying> {
    NSString *_identifier;
    NSMutableDictionary *_images;
}
@end

@implementation INIntent

- (instancetype)init
{
    if ((self = [super init])) {
        _identifier = [[[NSUUID UUID] UUIDString] copy];
        _images = [NSMutableDictionary new];
    }
    return self;
}

- (void)dealloc
{
    [_identifier release];
    [_images release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)identifier { return _identifier; }
- (void)setImage:(INImage *)image forParameterNamed:(NSString *)name { if (name) [_images setValue:image forKey:name]; }
- (INImage *)imageForParameterNamed:(NSString *)name { return name ? [_images objectForKey:name] : nil; }
- (INImage *)keyImage { return nil; }

@end

// what an app answers an intent with
@interface INIntentResponse : NSObject <NSCopying> {
    NSUserActivity *_userActivity;
}
@property (nullable, copy) NSUserActivity *userActivity;
@end

@implementation INIntentResponse

- (void)dealloc
{
    [_userActivity release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    INIntentResponse *copy = [[[self class] alloc] init];

    [copy setUserActivity:_userActivity];
    return copy;
}

- (NSUserActivity *)userActivity { return _userActivity; }

- (void)setUserActivity:(NSUserActivity *)activity
{
    [activity retain];
    [_userActivity release];
    _userActivity = activity;
}

@end

typedef enum { PDNeedsValue, PDNotRequired, PDUnsupported, PDSuccess, PDDisambiguation, PDConfirmation } PDResolution;

// how an app resolved one parameter, the system that asked would read it
@interface INIntentResolutionResult : NSObject {
    PDResolution _resolution;
    id _value;
    NSInteger _reason;
}
@end

@implementation INIntentResolutionResult

+ (instancetype)_resolution:(PDResolution)resolution value:(id)value reason:(NSInteger)reason
{
    INIntentResolutionResult *result = [[[self alloc] init] autorelease];

    result->_resolution = resolution;
    result->_value = [value copy];
    result->_reason = reason;
    return result;
}

- (void)dealloc
{
    [_value release];
    [super dealloc];
}

+ (instancetype)needsValue { return [self _resolution:PDNeedsValue value:nil reason:0]; }
+ (instancetype)notRequired { return [self _resolution:PDNotRequired value:nil reason:0]; }
+ (instancetype)unsupported { return [self _resolution:PDUnsupported value:nil reason:0]; }
+ (instancetype)unsupportedWithReason:(NSInteger)reason { return [self _resolution:PDUnsupported value:nil reason:reason]; }
+ (instancetype)confirmationRequiredWithItemToConfirm:(id)item forReason:(NSInteger)reason
{
    return [self _resolution:PDConfirmation value:item reason:reason];
}

- (BOOL)isEqual:(id)other
{
    if ([other class] != [self class])
        return NO;
    INIntentResolutionResult *result = other;
    return result->_resolution == _resolution && result->_reason == _reason && (result->_value == _value || [result->_value isEqual:_value]);
}

- (NSUInteger)hash { return (NSUInteger)_resolution + [_value hash]; }

- (NSString *)description
{
    static NSString *const names[] = { @"needs value", @"not required", @"unsupported", @"success", @"disambiguation", @"confirmation required" };

    return [NSString stringWithFormat:@"<%@: %@ %@>", [self class], names[_resolution], _value ?: @""];
}

@end

@interface INStringResolutionResult : INIntentResolutionResult
@end

@implementation INStringResolutionResult

+ (instancetype)successWithResolvedString:(NSString *)string { return [self _resolution:PDSuccess value:string reason:0]; }
+ (instancetype)disambiguationWithStringsToDisambiguate:(NSArray *)strings { return [self _resolution:PDDisambiguation value:strings reason:0]; }
+ (instancetype)confirmationRequiredWithStringToConfirm:(NSString *)string { return [self _resolution:PDConfirmation value:string reason:0]; }

@end

@interface INSendMessageIntent : INIntent {
    NSArray *_recipients;
    NSInteger _outgoingMessageType;
    NSString *_content;
    INSpeakableString *_speakableGroupName;
    NSString *_conversationIdentifier;
    NSString *_serviceName;
    INPerson *_sender;
    NSArray *_attachments;
}
@end

@implementation INSendMessageIntent

- (instancetype)initWithRecipients:(NSArray *)recipients outgoingMessageType:(NSInteger)outgoingMessageType
                           content:(NSString *)content speakableGroupName:(INSpeakableString *)speakableGroupName
            conversationIdentifier:(NSString *)conversationIdentifier serviceName:(NSString *)serviceName
                            sender:(INPerson *)sender attachments:(NSArray *)attachments
{
    if ((self = [super init])) {
        _recipients = [recipients copy];
        _outgoingMessageType = outgoingMessageType;
        _content = [content copy];
        _speakableGroupName = [speakableGroupName retain];
        _conversationIdentifier = [conversationIdentifier copy];
        _serviceName = [serviceName copy];
        _sender = [sender retain];
        _attachments = [attachments copy];
    }
    return self;
}

- (void)dealloc
{
    [_recipients release];
    [_content release];
    [_speakableGroupName release];
    [_conversationIdentifier release];
    [_serviceName release];
    [_sender release];
    [_attachments release];
    [super dealloc];
}

- (NSArray *)recipients { return _recipients; }
- (NSInteger)outgoingMessageType { return _outgoingMessageType; }
- (NSString *)content { return _content; }
- (INSpeakableString *)speakableGroupName { return _speakableGroupName; }
- (NSString *)conversationIdentifier { return _conversationIdentifier; }
- (NSString *)serviceName { return _serviceName; }
- (INPerson *)sender { return _sender; }
- (NSArray *)attachments { return _attachments; }

@end

@interface INInteraction : NSObject {
    INIntent *_intent;
    id _intentResponse;
    NSString *_identifier;
    NSString *_groupIdentifier;
    NSInteger _direction;
}
@end

@implementation INInteraction

- (instancetype)initWithIntent:(INIntent *)intent response:(id)response
{
    if ((self = [super init])) {
        _intent = [intent retain];
        _intentResponse = [response retain];
        _identifier = [[[NSUUID UUID] UUIDString] copy];
    }
    return self;
}

- (void)dealloc
{
    [_intent release];
    [_intentResponse release];
    [_identifier release];
    [_groupIdentifier release];
    [super dealloc];
}

- (INIntent *)intent { return _intent; }
- (id)intentResponse { return _intentResponse; }
- (NSString *)identifier { return _identifier; }
- (void)setIdentifier:(NSString *)value { [_identifier release]; _identifier = [value copy]; }
- (NSString *)groupIdentifier { return _groupIdentifier; }
- (void)setGroupIdentifier:(NSString *)value { [_groupIdentifier release]; _groupIdentifier = [value copy]; }
- (NSInteger)direction { return _direction; }
- (void)setDirection:(NSInteger)value { _direction = value; }

// nothing receives donations here, so they succeed without going anywhere
- (void)donateInteractionWithCompletion:(void (^)(NSError *))completion
{
    if (completion == nil)
        return;
    completion = [[completion copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        completion(nil);
    });
}

+ (void)deleteAllInteractionsWithCompletion:(void (^)(NSError *))completion
{
    if (completion)
        completion(nil);
}

+ (void)deleteInteractionsWithIdentifiers:(NSArray *)identifiers completion:(void (^)(NSError *))completion
{
    if (completion)
        completion(nil);
}

+ (void)deleteInteractionsWithGroupIdentifier:(NSString *)groupIdentifier completion:(void (^)(NSError *))completion
{
    if (completion)
        completion(nil);
}

@end
