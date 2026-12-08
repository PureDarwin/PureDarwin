// NSPersonNameComponents.m - the parts of a person's name, held as given
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/NSPersonNameComponents.h>
#import <Foundation/NSString.h>
#import <Foundation/NSCoder.h>

#define NAME_PROPERTY(getter, setter, ivar) \
    - (NSString *)getter { return ivar; } \
    - (void)setter:(NSString *)value { if (value != ivar) { [ivar release]; ivar = [value copy]; } }

@implementation NSPersonNameComponents

NAME_PROPERTY(namePrefix, setNamePrefix, _namePrefix)
NAME_PROPERTY(givenName, setGivenName, _givenName)
NAME_PROPERTY(middleName, setMiddleName, _middleName)
NAME_PROPERTY(familyName, setFamilyName, _familyName)
NAME_PROPERTY(nameSuffix, setNameSuffix, _nameSuffix)
NAME_PROPERTY(nickname, setNickname, _nickname)

- (NSPersonNameComponents *)phoneticRepresentation { return _phoneticRepresentation; }

- (void)setPhoneticRepresentation:(NSPersonNameComponents *)value
{
    if (value != _phoneticRepresentation) {
        [_phoneticRepresentation release];
        _phoneticRepresentation = [value copy];
    }
}

+ (BOOL)supportsSecureCoding { return YES; }

- (void)dealloc
{
    [_namePrefix release];
    [_givenName release];
    [_middleName release];
    [_familyName release];
    [_nameSuffix release];
    [_nickname release];
    [_phoneticRepresentation release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    NSPersonNameComponents *copy = [[NSPersonNameComponents alloc] init];

    copy.namePrefix = _namePrefix;
    copy.givenName = _givenName;
    copy.middleName = _middleName;
    copy.familyName = _familyName;
    copy.nameSuffix = _nameSuffix;
    copy.nickname = _nickname;
    copy.phoneticRepresentation = _phoneticRepresentation;
    return copy;
}

- (BOOL)isEqual:(id)other
{
    NSPersonNameComponents *o = other;

    if (![other isKindOfClass:[NSPersonNameComponents class]])
        return NO;
#define SAME(a, b) ((a) == (b) || [(a) isEqual:(b)])
    return SAME(_namePrefix, o->_namePrefix) && SAME(_givenName, o->_givenName) && SAME(_middleName, o->_middleName)
        && SAME(_familyName, o->_familyName) && SAME(_nameSuffix, o->_nameSuffix) && SAME(_nickname, o->_nickname)
        && SAME(_phoneticRepresentation, o->_phoneticRepresentation);
#undef SAME
}

- (NSUInteger)hash
{
    return [_givenName hash] ^ [_familyName hash];
}

- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:_namePrefix forKey:@"NS.namePrefix"];
    [coder encodeObject:_givenName forKey:@"NS.givenName"];
    [coder encodeObject:_middleName forKey:@"NS.middleName"];
    [coder encodeObject:_familyName forKey:@"NS.familyName"];
    [coder encodeObject:_nameSuffix forKey:@"NS.nameSuffix"];
    [coder encodeObject:_nickname forKey:@"NS.nickname"];
    [coder encodeObject:_phoneticRepresentation forKey:@"NS.phoneticRepresentation"];
}

- (instancetype)initWithCoder:(NSCoder *)coder
{
    if ((self = [super init])) {
        _namePrefix = [[coder decodeObjectForKey:@"NS.namePrefix"] copy];
        _givenName = [[coder decodeObjectForKey:@"NS.givenName"] copy];
        _middleName = [[coder decodeObjectForKey:@"NS.middleName"] copy];
        _familyName = [[coder decodeObjectForKey:@"NS.familyName"] copy];
        _nameSuffix = [[coder decodeObjectForKey:@"NS.nameSuffix"] copy];
        _nickname = [[coder decodeObjectForKey:@"NS.nickname"] copy];
        _phoneticRepresentation = [[coder decodeObjectForKey:@"NS.phoneticRepresentation"] copy];
    }
    return self;
}

@end
