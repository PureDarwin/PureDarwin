// SPDX-License-Identifier: MIT
// CAKeyframeAnimation, a property animation through a list of values
#import <QuartzCore/CAKeyframeAnimation.h>

NSString *const kCAAnimationLinear = @"linear";
NSString *const kCAAnimationDiscrete = @"discrete";
NSString *const kCAAnimationPaced = @"paced";
NSString *const kCAAnimationCubic = @"cubic";
NSString *const kCAAnimationCubicPaced = @"cubicPaced";

@implementation CAKeyframeAnimation

-(void)dealloc {
   [_values release];
   CGPathRelease(_path);
   [_keyTimes release];
   [_timingFunctions release];
   [_calculationMode release];
   [super dealloc];
}

-(NSArray *)values { return _values; }
-(void)setValues:(NSArray *)value { value=[value copy]; [_values release]; _values=value; }

-(CGPathRef)path { return _path; }
-(void)setPath:(CGPathRef)value { CGPathRetain(value); CGPathRelease(_path); _path=value; }

-(NSArray *)keyTimes { return _keyTimes; }
-(void)setKeyTimes:(NSArray *)value { value=[value copy]; [_keyTimes release]; _keyTimes=value; }

-(NSArray *)timingFunctions { return _timingFunctions; }
-(void)setTimingFunctions:(NSArray *)value { value=[value copy]; [_timingFunctions release]; _timingFunctions=value; }

-(NSString *)calculationMode { return _calculationMode ? _calculationMode : kCAAnimationLinear; }
-(void)setCalculationMode:(NSString *)value { value=[value copy]; [_calculationMode release]; _calculationMode=value; }

@end
