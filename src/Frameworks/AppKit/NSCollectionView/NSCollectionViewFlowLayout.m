// NSCollectionViewFlowLayout.m - the layout object of a collection view, and the line by line layout
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSCollectionViewFlowLayout.h>

@implementation NSCollectionViewLayout

- (instancetype)initWithCoder:(NSCoder *)coder
{
    return [self init];
}

- (void)encodeWithCoder:(NSCoder *)coder
{
}

- (NSCollectionView *)collectionView
{
    return _collectionView;
}

- (void)_pdSetCollectionView:(NSCollectionView *)cv
{
    _collectionView = cv;
}

- (void)invalidateLayout
{
}

- (NSSize)collectionViewContentSize
{
    return NSZeroSize;
}

@end

@implementation NSCollectionViewFlowLayout

@synthesize minimumLineSpacing = _minimumLineSpacing, minimumInteritemSpacing = _minimumInteritemSpacing;
@synthesize itemSize = _itemSize, estimatedItemSize = _estimatedItemSize, scrollDirection = _scrollDirection;
@synthesize headerReferenceSize = _headerReferenceSize, footerReferenceSize = _footerReferenceSize, sectionInset = _sectionInset;
@synthesize sectionHeadersPinToVisibleBounds = _sectionHeadersPinToVisibleBounds;
@synthesize sectionFootersPinToVisibleBounds = _sectionFootersPinToVisibleBounds;

// the defaults macOS documents: 50 by 50 items, 10 points between lines and between items
- (instancetype)init
{
    if ((self = [super init]) == nil)
        return nil;
    _itemSize = NSMakeSize(50, 50);
    _minimumLineSpacing = 10;
    _minimumInteritemSpacing = 10;
    return self;
}

@end
