// NSCollectionViewFlowLayout.h - the layout object of a collection view, and the line by line layout
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <AppKit/NSView.h>
#import <AppKit/NSModernAppKit.h>

@class NSCollectionView;

typedef NS_ENUM(NSInteger, NSCollectionViewScrollDirection) {
    NSCollectionViewScrollDirectionVertical,
    NSCollectionViewScrollDirectionHorizontal
};

@interface NSCollectionViewLayout : NSObject <NSCoding> {
    NSCollectionView *_collectionView;
}
@property (readonly, weak) NSCollectionView *collectionView;
- (void)invalidateLayout;
- (NSSize)collectionViewContentSize;
@end

@interface NSCollectionViewFlowLayout : NSCollectionViewLayout {
    CGFloat _minimumLineSpacing, _minimumInteritemSpacing;
    NSSize _itemSize, _estimatedItemSize, _headerReferenceSize, _footerReferenceSize;
    NSEdgeInsets _sectionInset;
    NSCollectionViewScrollDirection _scrollDirection;
    BOOL _sectionHeadersPinToVisibleBounds, _sectionFootersPinToVisibleBounds;
}
@property CGFloat minimumLineSpacing;
@property CGFloat minimumInteritemSpacing;
@property NSSize itemSize;
@property NSSize estimatedItemSize;
@property NSCollectionViewScrollDirection scrollDirection;
@property NSSize headerReferenceSize;
@property NSSize footerReferenceSize;
@property NSEdgeInsets sectionInset;
@property BOOL sectionHeadersPinToVisibleBounds;
@property BOOL sectionFootersPinToVisibleBounds;
@end
