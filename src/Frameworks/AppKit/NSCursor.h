/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/NSObject.h>
#import <Foundation/NSGeometry.h>

@class NSImage, NSColor, NSEvent;

NS_ASSUME_NONNULL_BEGIN


@interface NSCursor : NSObject <NSCoding> {
    NSImage *_image;
    NSPoint _hotSpot;
    BOOL _isSetOnMouseEntered;
    BOOL _isSetOnMouseExited;
    id _platformCursor;
}

+ (NSCursor *)currentCursor;
+ (NSCursor *)currentSystemCursor;

+ (NSCursor *)arrowCursor;
+ (NSCursor *)closedHandCursor;
+ (NSCursor *)contextualMenuCursor;
+ (NSCursor *)crosshairCursor;
+ (NSCursor *)disappearingItemCursor;
+ (NSCursor *)IBeamCursor;
+ (NSCursor *)openHandCursor;
+ (NSCursor *)pointingHandCursor;
+ (NSCursor *)resizeDownCursor;
+ (NSCursor *)resizeLeftCursor;
+ (NSCursor *)resizeLeftRightCursor;
+ (NSCursor *)resizeRightCursor;
+ (NSCursor *)resizeUpCursor;
+ (NSCursor *)resizeUpDownCursor;

+ (NSCursor *)dragCopyCursor;
+ (NSCursor *)dragLinkCursor;
+ (NSCursor *)operationNotAllowedCursor;

+ (void)hide;
+ (void)unhide;

+ (void)setHiddenUntilMouseMoves:(BOOL)flag;
// the pointer moved: a cursor hidden until it does comes back
+ (void)_pdPointerMoved;

- (instancetype)initWithImage:(NSImage *)image foregroundColorHint:(NSColor *)foregroundHint backgroundColorHint:(NSColor *)backgroundHint hotSpot:(NSPoint)hotSpot;
- (instancetype)initWithImage:(NSImage *)image hotSpot:(NSPoint)hotSpot;

- (NSImage *)image;
- (NSPoint)hotSpot;

- (BOOL)isSetOnMouseEntered;
- (BOOL)isSetOnMouseExited;

- (void)setOnMouseEntered:(BOOL)value;
- (void)setOnMouseExited:(BOOL)value;

- (void)mouseEntered:(NSEvent *)event;
- (void)mouseExited:(NSEvent *)event;

- (void)pop;

- (void)set;

- (void)push;
+ (void)pop;

@end

typedef NS_OPTIONS(NSUInteger, NSCursorFrameResizePosition) {
    NSCursorFrameResizePositionTop = 1 << 0,
    NSCursorFrameResizePositionLeft = 1 << 1,
    NSCursorFrameResizePositionBottom = 1 << 2,
    NSCursorFrameResizePositionRight = 1 << 3,
    NSCursorFrameResizePositionTopLeft = NSCursorFrameResizePositionTop | NSCursorFrameResizePositionLeft,
    NSCursorFrameResizePositionTopRight = NSCursorFrameResizePositionTop | NSCursorFrameResizePositionRight,
    NSCursorFrameResizePositionBottomLeft = NSCursorFrameResizePositionBottom | NSCursorFrameResizePositionLeft,
    NSCursorFrameResizePositionBottomRight = NSCursorFrameResizePositionBottom | NSCursorFrameResizePositionRight,
};

typedef NS_OPTIONS(NSUInteger, NSCursorFrameResizeDirections) {
    NSCursorFrameResizeDirectionsInward = 1 << 0,
    NSCursorFrameResizeDirectionsOutward = 1 << 1,
    NSCursorFrameResizeDirectionsAll = NSCursorFrameResizeDirectionsInward | NSCursorFrameResizeDirectionsOutward,
};

@interface NSCursor (ModernCursors)
+ (NSCursor *)IBeamCursorForVerticalLayout;
+ (NSCursor *)busyButClickableCursor;
+ (NSCursor *)columnResizeCursor;
+ (NSCursor *)rowResizeCursor;
+ (NSCursor *)zoomInCursor;
+ (NSCursor *)zoomOutCursor;
+ (NSCursor *)columnResizeCursorInDirections:(NSUInteger)directions;
+ (NSCursor *)rowResizeCursorInDirections:(NSUInteger)directions;
+ (NSCursor *)frameResizeCursorFromPosition:(NSCursorFrameResizePosition)position inDirections:(NSCursorFrameResizeDirections)directions;
@end



NS_ASSUME_NONNULL_END
