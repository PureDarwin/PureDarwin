// NSDataAsset.h - a data set of an app bundle's asset catalog
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

typedef NSString *NSDataAssetName;

@interface NSDataAsset : NSObject <NSCopying> {
    NSDataAssetName _name;
    NSData *_data;
    NSString *_typeIdentifier;
}

- (instancetype)initWithName:(NSDataAssetName)name;
- (instancetype)initWithName:(NSDataAssetName)name bundle:(NSBundle *)bundle;

@property (readonly, copy) NSDataAssetName name;
@property (readonly, copy) NSData *data;
@property (readonly, copy) NSString *typeIdentifier;

@end
