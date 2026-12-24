// NSTreeNode.m - a node in a tree of model objects
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSTreeNode.h>
#import <Foundation/Foundation.h>

@implementation NSTreeNode

+ (instancetype)treeNodeWithRepresentedObject:(id)modelObject
{
    return [[[self alloc] initWithRepresentedObject:modelObject] autorelease];
}

- (instancetype)initWithRepresentedObject:(id)modelObject
{
    if ((self = [super init]) == nil)
        return nil;
    _representedObject = [modelObject retain];
    _children = [[NSMutableArray alloc] init];
    return self;
}

- (instancetype)init
{
    return [self initWithRepresentedObject:nil];
}

- (void)dealloc
{
    for (NSTreeNode *child in _children)
        child->_parent = nil;
    [_children release];
    [_representedObject release];
    [super dealloc];
}

- (id)representedObject
{
    return _representedObject;
}

- (NSTreeNode *)parentNode
{
    return _parent;
}

- (BOOL)isLeaf
{
    return [_children count] == 0;
}

- (NSArray *)childNodes
{
    return [NSArray arrayWithArray:_children];
}

// key-value coding's array proxy, so every change goes through the two methods below
- (NSMutableArray *)mutableChildNodes
{
    return [self mutableArrayValueForKey:@"childNodes"];
}

- (void)insertObject:(NSTreeNode *)node inChildNodesAtIndex:(NSUInteger)index
{
    NSTreeNode *old;

    if (node == nil)
        [NSException raise:NSInvalidArgumentException format:@"-[NSTreeNode %s]: the node is nil", sel_getName(_cmd)];
    old = node->_parent;
    [node retain];
    if (old != nil) {
        NSUInteger was = [old->_children indexOfObjectIdenticalTo:node];

        [[old mutableChildNodes] removeObjectAtIndex:was];
        if (old == self && was < index)
            index--;
    }
    [_children insertObject:node atIndex:index];
    node->_parent = self;
    [node release];
}

- (void)removeObjectFromChildNodesAtIndex:(NSUInteger)index
{
    ((NSTreeNode *)[_children objectAtIndex:index])->_parent = nil;
    [_children removeObjectAtIndex:index];
}

- (NSUInteger)countOfChildNodes
{
    return [_children count];
}

- (id)objectInChildNodesAtIndex:(NSUInteger)index
{
    return [_children objectAtIndex:index];
}

- (NSIndexPath *)indexPath
{
    NSUInteger depth = 0;
    NSUInteger *indexes;
    NSIndexPath *path;

    for (NSTreeNode *node = self; node->_parent != nil; node = node->_parent)
        depth++;
    indexes = calloc(depth + 1, sizeof(*indexes));
    for (NSTreeNode *node = self; node->_parent != nil; node = node->_parent)
        indexes[--depth] = [node->_parent->_children indexOfObjectIdenticalTo:node];
    for (NSTreeNode *node = self; node->_parent != nil; node = node->_parent)
        depth++;
    path = [NSIndexPath indexPathWithIndexes:indexes length:depth];
    free(indexes);
    return path;
}

- (NSTreeNode *)descendantNodeAtIndexPath:(NSIndexPath *)indexPath
{
    NSTreeNode *node = self;

    for (NSUInteger i = 0; i < [indexPath length]; i++) {
        NSUInteger index = [indexPath indexAtPosition:i];

        if (index >= [node->_children count])
            return nil;
        node = [node->_children objectAtIndex:index];
    }
    return node;
}

// the descriptors' keys are read from the represented objects
- (void)sortWithSortDescriptors:(NSArray *)sortDescriptors recursively:(BOOL)recursively
{
    NSArray *sorted = [_children sortedArrayUsingComparator:^NSComparisonResult(NSTreeNode *a, NSTreeNode *b) {
        for (NSSortDescriptor *descriptor in sortDescriptors) {
            NSComparisonResult result = [descriptor compareObject:a->_representedObject toObject:b->_representedObject];

            if (result != NSOrderedSame)
                return result;
        }
        return NSOrderedSame;
    }];

    if ([_children count] > 1) {
        [self willChangeValueForKey:@"childNodes"];
        [_children setArray:sorted];
        [self didChangeValueForKey:@"childNodes"];
    }
    if (recursively)
        for (NSTreeNode *child in _children)
            [child sortWithSortDescriptors:sortDescriptors recursively:YES];
}

- (NSString *)description
{
    return [NSString stringWithFormat:@"<%@ %p, %lu child nodes, represented object %@>", [self class], self, (unsigned long)[_children count], _representedObject];
}

@end
