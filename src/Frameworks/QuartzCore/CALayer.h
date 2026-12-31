
#import <Foundation/Foundation.h>
#import <ApplicationServices/ApplicationServices.h>
#import <QuartzCore/CATransform3D.h>
#import <QuartzCore/CAAction.h>
#import <OpenGL/OpenGL.h>

@class CAAnimation, CALayerContext;

enum {
    kCALayerNotSizable = 0x00,
    kCALayerMinXMargin = 0x01,
    kCALayerWidthSizable = 0x02,
    kCALayerMaxXMargin = 0x04,
    kCALayerMinYMargin = 0x08,
    kCALayerHeightSizable = 0x10,
    kCALayerMaxYMargin = 0x20,
};

typedef NS_OPTIONS(unsigned int, CAEdgeAntialiasingMask) {
    kCALayerLeftEdge = 1U << 0,
    kCALayerRightEdge = 1U << 1,
    kCALayerBottomEdge = 1U << 2,
    kCALayerTopEdge = 1U << 3,
};

typedef NS_OPTIONS(NSUInteger, CACornerMask) {
    kCALayerMinXMinYCorner = 1U << 0,
    kCALayerMaxXMinYCorner = 1U << 1,
    kCALayerMinXMaxYCorner = 1U << 2,
    kCALayerMaxXMaxYCorner = 1U << 3,
};

typedef NSString *CADynamicRange;
CA_EXPORT CADynamicRange const CADynamicRangeAutomatic;
CA_EXPORT CADynamicRange const CADynamicRangeStandard;
CA_EXPORT CADynamicRange const CADynamicRangeConstrainedHigh;
CA_EXPORT CADynamicRange const CADynamicRangeHigh;

CA_EXPORT NSString *const kCAFilterLinear;
CA_EXPORT NSString *const kCAFilterNearest;
CA_EXPORT NSString *const kCAFilterTrilinear;

// how contents sit in the bounds (contentsGravity)
CA_EXPORT NSString *const kCAGravityCenter;
CA_EXPORT NSString *const kCAGravityTop;
CA_EXPORT NSString *const kCAGravityBottom;
CA_EXPORT NSString *const kCAGravityLeft;
CA_EXPORT NSString *const kCAGravityRight;
CA_EXPORT NSString *const kCAGravityTopLeft;
CA_EXPORT NSString *const kCAGravityTopRight;
CA_EXPORT NSString *const kCAGravityBottomLeft;
CA_EXPORT NSString *const kCAGravityBottomRight;
CA_EXPORT NSString *const kCAFillModeRemoved;
CA_EXPORT NSString *const kCAFillModeForwards;
CA_EXPORT NSString *const kCAFillModeBackwards;
CA_EXPORT NSString *const kCAFillModeBoth;
CA_EXPORT NSString *const kCAGravityResize;
CA_EXPORT NSString *const kCAGravityResizeAspect;
CA_EXPORT NSString *const kCAGravityResizeAspectFill;

typedef NSString *CALayerCornerCurve;
CA_EXPORT CALayerCornerCurve const kCACornerCurveCircular;
CA_EXPORT CALayerCornerCurve const kCACornerCurveContinuous;

@interface CALayer : NSObject {
    CALayerContext *_context;
    CALayer *_superlayer;
    NSArray *_sublayers;
    id _delegate;
    CGPoint _anchorPoint;
    CGPoint _position;
    CGRect _bounds;
    float _opacity;
    BOOL _opaque;
    id _contents;
    CATransform3D _transform;
    CATransform3D _sublayerTransform;
    NSString *_minificationFilter;
    NSString *_magnificationFilter;
    BOOL _needsDisplay;
    NSMutableDictionary *_animations;
    NSNumber *_textureId;
    // bumped on each contents change, so the renderer uploads a new image
    uint32_t _contentsSeed;
    CGFloat _contentsScale;
    CGFloat _contentsHeadroom;
    BOOL _shouldRasterize;
    CGFloat _rasterizationScale;
    NSString *_contentsGravity;
    NSString *_name;
    BOOL _hidden;
    BOOL _masksToBounds;
    BOOL _geometryFlipped;
    BOOL _contentsOpaque;
    BOOL _doubleSided;
    CAEdgeAntialiasingMask _edgeAntialiasingMask;
    CGFloat _cornerRadius;
    CACornerMask _maskedCorners;
    CGFloat _zPosition;
    CGFloat _borderWidth;
    CGRect _contentsRect;
    CGRect _contentsCenter;
    CGColorRef _backgroundColor;
    CGColorRef _borderColor;
    CALayer *_mask;
    CADynamicRange _preferredDynamicRange;
    CGColorRef _shadowColor;
    float _shadowOpacity;
    CGSize _shadowOffset;
    CGFloat _shadowRadius;
    CGPathRef _shadowPath;
}

+ (instancetype)layer;

@property(readonly) CALayer *superlayer;
@property(copy) NSArray *sublayers;
@property(assign) id delegate;
@property CGPoint anchorPoint;
@property CGPoint position;
@property CGRect bounds;
@property CGRect frame;
@property unsigned int autoresizingMask;
// draws the layer and its sublayers with the CPU, in the layer's own coordinates
- (void)renderInContext:(CGContextRef)context;
- (void)resizeSublayersWithOldSize:(CGSize)size;
- (void)resizeWithOldSuperlayerSize:(CGSize)size;
@property float opacity;
@property BOOL opaque;
@property(retain) id contents;
@property CATransform3D transform;
- (CGAffineTransform)affineTransform;
- (void)setAffineTransform:(CGAffineTransform)m;
@property CATransform3D sublayerTransform;

@property(copy) NSString *minificationFilter;
@property(copy) NSString *magnificationFilter;
// backing pixels per point, stored only, the renderer draws at 1
@property CGFloat contentsScale;
@property CGFloat contentsHeadroom;
// rasterizing is a caching hint, PD's renderer draws the layer tree every frame either way
@property BOOL shouldRasterize;
@property CGFloat rasterizationScale;
// stored for the app: the renderer places contents at the origin
@property(copy) NSString *contentsGravity;
@property(copy) NSString *name;
@property (getter=isHidden) BOOL hidden;
@property BOOL masksToBounds;
@property (getter=isGeometryFlipped) BOOL geometryFlipped;
- (BOOL)contentsAreFlipped;
@property BOOL contentsOpaque;
@property (getter=isDoubleSided) BOOL doubleSided;
@property CAEdgeAntialiasingMask edgeAntialiasingMask;
@property CGFloat cornerRadius;
@property CACornerMask maskedCorners;
@property (copy) CALayerCornerCurve cornerCurve;
@property (nullable, copy) NSDictionary *actions;
- (CFTimeInterval)convertTime:(CFTimeInterval)t fromLayer:(nullable CALayer *)l;
@property CGFloat zPosition;
@property CGFloat borderWidth;
@property CGRect contentsRect;
@property CGRect contentsCenter;
@property CGColorRef backgroundColor;
@property CGColorRef borderColor;
@property (retain) CALayer *mask;
@property CGColorRef shadowColor;
@property float shadowOpacity;
@property CGSize shadowOffset;
@property CGFloat shadowRadius;
@property CGPathRef shadowPath;
@property (copy) CADynamicRange preferredDynamicRange;
- (BOOL)isOpaque;

- init;

- (void)addSublayer:(CALayer *)layer;
- (void)replaceSublayer:(CALayer *)layer with:(CALayer *)other;
- (void)display;
- (void)displayIfNeeded;
- (void)drawInContext:(CGContextRef)context;
- (BOOL)needsDisplay;
- (void)removeFromSuperlayer;
- (void)setNeedsDisplay;
- (void)setNeedsDisplayInRect:(CGRect)rect;

- (void)addAnimation:(CAAnimation *)animation forKey:(NSString *)key;
- (CAAnimation *)animationForKey:(NSString *)key;
- (void)removeAllAnimations;
- (void)removeAnimationForKey:(NSString *)key;
- (NSArray *)animationKeys;

- (id<CAAction>)actionForKey:(NSString *)key;

- (void)insertSublayer:(CALayer *)layer atIndex:(unsigned)index;
- (void)insertSublayer:(CALayer *)layer below:(CALayer *)sibling;
- (void)insertSublayer:(CALayer *)layer above:(CALayer *)sibling;
@property BOOL wantsExtendedDynamicRangeContent;
@end

@interface NSObject (CALayerDelegate)

- (void)displayLayer:(CALayer *)layer;
- (void)drawLayer:(CALayer *)layer inContext:(CGContextRef)context;

@end

@protocol CALayerDelegate <NSObject>
@optional
- (void)displayLayer:(CALayer *)layer;
- (void)drawLayer:(CALayer *)layer inContext:(CGContextRef)ctx;
- (void)layerWillDraw:(CALayer *)layer;
- (void)layoutSublayersOfLayer:(CALayer *)layer;
- (nullable id)actionForLayer:(CALayer *)layer forKey:(NSString *)event;
@end
