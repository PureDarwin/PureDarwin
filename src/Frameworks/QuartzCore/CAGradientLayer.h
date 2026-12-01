// SPDX-License-Identifier: MIT
#import <QuartzCore/CALayer.h>

typedef NSString *CAGradientLayerType;
extern CAGradientLayerType const kCAGradientLayerAxial;
extern CAGradientLayerType const kCAGradientLayerRadial;
extern CAGradientLayerType const kCAGradientLayerConic;

@interface CAGradientLayer : CALayer {
    NSArray *_colors;
    NSArray *_locations;
    CGPoint _startPoint;
    CGPoint _endPoint;
    CAGradientLayerType _type;
}
@property(copy) NSArray *colors;
@property(copy) NSArray *locations;
@property CGPoint startPoint;
@property CGPoint endPoint;
@property(copy) CAGradientLayerType type;
@end
