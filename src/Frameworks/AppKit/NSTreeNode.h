// NSTreeNode.h - a node in a tree of model objects
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>

@class NSArray<ObjectType>, NSMutableArray<ObjectType>, NSIndexPath, NSSortDescriptor;

NS_ASSUME_NONNULL_BEGIN

@interface NSTreeNode : NSObject {
    id _representedObject;
    NSTreeNode *_parent;
    NSMutableArray *_children;
}

+ (instancetype)treeNodeWithRepresentedObject:(nullable id)modelObject;
- (instancetype)initWithRepresentedObject:(nullable id)modelObject;

@property(nullable, readonly, strong) id representedObject;
@property(readonly, strong) NSIndexPath *indexPath;
@property(readonly, getter=isLeaf) BOOL leaf;
@property(nullable, readonly, copy) NSArray<NSTreeNode *> *childNodes;
@property(readonly, strong) NSMutableArray<NSTreeNode *> *mutableChildNodes;
@property(nullable, readonly, assign) NSTreeNode *parentNode;

- (nullable NSTreeNode *)descendantNodeAtIndexPath:(NSIndexPath *)indexPath;
- (void)sortWithSortDescriptors:(NSArray<NSSortDescriptor *> *)sortDescriptors recursively:(BOOL)recursively;

@end

NS_ASSUME_NONNULL_END
