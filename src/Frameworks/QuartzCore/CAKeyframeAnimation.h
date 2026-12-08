// SPDX-License-Identifier: MIT
// CAKeyframeAnimation, a property animation through a list of values
#import <QuartzCore/CABasicAnimation.h>
#import <CoreGraphics/CoreGraphics.h>

extern NSString *const kCAAnimationLinear;
extern NSString *const kCAAnimationDiscrete;
extern NSString *const kCAAnimationPaced;
extern NSString *const kCAAnimationCubic;
extern NSString *const kCAAnimationCubicPaced;

@interface CAKeyframeAnimation : CAPropertyAnimation {
    NSArray *_values;
    CGPathRef _path;
    NSArray *_keyTimes;
    NSArray *_timingFunctions;
    NSString *_calculationMode;
}

@property(copy) NSArray *values;
@property CGPathRef path;
@property(copy) NSArray *keyTimes;
@property(copy) NSArray *timingFunctions;
@property(copy) NSString *calculationMode;

@end
