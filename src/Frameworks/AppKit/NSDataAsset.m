// NSDataAsset.m - a data set of an app bundle's asset catalog
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSDataAsset.h>
#import "PDAssetCatalog.h"

@implementation NSDataAsset

- (instancetype)initWithName:(NSDataAssetName)name
{
    return [self initWithName:name bundle:[NSBundle mainBundle]];
}

// nil when the bundle's catalog has no data set of that name, as on macOS
- (instancetype)initWithName:(NSDataAssetName)name bundle:(NSBundle *)bundle
{
    NSString *type = nil;
    NSData *data = PDAssetCatalogDataNamed(bundle ? bundle : [NSBundle mainBundle], name, &type);

    if (data == nil) {
        [self release];
        return nil;
    }
    _name = [name copy];
    _data = [data copy];
    _typeIdentifier = [type copy];
    return self;
}

- (void)dealloc
{
    [_name release];
    [_data release];
    [_typeIdentifier release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [self retain];
}

- (NSDataAssetName)name { return _name; }
- (NSData *)data { return _data; }
- (NSString *)typeIdentifier { return _typeIdentifier; }

@end
