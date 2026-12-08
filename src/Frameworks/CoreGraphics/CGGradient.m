/* Copyright (c) 2006-2009 Christopher J. W. Lloyd and the Cocotron contributors
   Copyright (c) 2026 The PureDarwin Project

Based on Cocotron's CGGradient.m, changed by PureDarwin.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <CoreGraphics/CGGradient.h>
#import <CoreGraphics/CGColor.h>
#import <CoreGraphics/CGContext.h>
#import <CoreGraphics/CGFunction.h>
#import <CoreGraphics/CGShading.h>
#import <Foundation/Foundation.h>
#include <string.h>

// a gradient is its colors as component arrays with alpha last, at their locations
@interface PDGradient : NSObject {
@public
    CGColorSpaceRef space;
    size_t count, stride;
    CGFloat *components, *locations;
}
@end

@implementation PDGradient
- (void)dealloc
{
    CGColorSpaceRelease(space);
    free(components);
    free(locations);
    [super dealloc];
}
@end

CGGradientRef CGGradientCreateWithColorComponents(CGColorSpaceRef colorSpace,const CGFloat components[],const CGFloat locations[],size_t count) {
   if(colorSpace==NULL || components==NULL || count==0)
    return NULL;

   PDGradient *g=[[PDGradient alloc] init];
   size_t i;

   g->space=CGColorSpaceRetain(colorSpace);
   g->count=count;
   g->stride=CGColorSpaceGetNumberOfComponents(colorSpace)+1;
   g->components=malloc(sizeof(CGFloat)*g->stride*count);
   g->locations=malloc(sizeof(CGFloat)*count);
   memcpy(g->components,components,sizeof(CGFloat)*g->stride*count);
   // no locations: the colors spread evenly from 0 to 1
   for(i=0;i<count;i++)
    g->locations[i]=locations!=NULL ? locations[i] : (count>1 ? (CGFloat)i/(count-1) : 0);
   return (CGGradientRef)g;
}

CGGradientRef CGGradientCreateWithColors(CGColorSpaceRef colorSpace,CFArrayRef colors,const CGFloat locations[]) {
   CFIndex i,count=CFArrayGetCount(colors);
   size_t  numberOfComponents=CGColorSpaceGetNumberOfComponents(colorSpace)+1;
   CGFloat components[count*numberOfComponents];
   
   for(i=0;i<count;i++){
    CGColorRef color=(CGColorRef)CFArrayGetValueAtIndex(colors,i);
    size_t     checkNumberOfComponents=CGColorGetNumberOfComponents(color);
    size_t     j;
    
    if(checkNumberOfComponents==numberOfComponents){
     const CGFloat *copy=CGColorGetComponents(color);
     
     for(j=0;j<numberOfComponents;j++)
      components[i*numberOfComponents+j]=copy[j];
    }
    else {
     NSLog(@"CGGradientCreateWithColors, color spaces don't match, conversion not implemented");
     for(j=0;j<numberOfComponents;j++)
      components[i*numberOfComponents+j]=0;
    }
    
   }
   
   return CGGradientCreateWithColorComponents(colorSpace,components,locations,count);
}

void CGGradientRelease(CGGradientRef self) {
   if(self==NULL)
    return;
   
   CFRelease(self);
}

CGGradientRef CGGradientRetain(CGGradientRef self) {
   if(self==NULL)
    return NULL;
   
   return (CGGradientRef)CFRetain(self);
}

// the color at t: the first color before the first location, the last after the last, a blend between neighbours
static void gradientEvaluate(void *info,const CGFloat *in,CGFloat *out) {
   PDGradient *g=info;
   CGFloat t=in[0];
   size_t i,j;

   if(t<=g->locations[0] || g->count==1){
    memcpy(out,g->components,sizeof(CGFloat)*g->stride);
    return;
   }
   for(i=1;i<g->count;i++){
    if(t<=g->locations[i]){
     CGFloat span=g->locations[i]-g->locations[i-1],f=span>0 ? (t-g->locations[i-1])/span : 1;

     for(j=0;j<g->stride;j++)
      out[j]=g->components[(i-1)*g->stride+j]*(1-f)+g->components[i*g->stride+j]*f;
     return;
    }
   }
   memcpy(out,g->components+(g->count-1)*g->stride,sizeof(CGFloat)*g->stride);
}

static void gradientReleaseInfo(void *info) {
   [(id)info release];
}

static CGFunctionRef gradientFunction(PDGradient *g) {
   CGFloat domain[2]={0,1},range[2*(g->stride)];
   CGFunctionCallbacks callbacks={0,gradientEvaluate,gradientReleaseInfo};
   size_t i;

   for(i=0;i<g->stride;i++){
    range[2*i]=0;
    range[2*i+1]=1;
   }
   return CGFunctionCreate([g retain],1,domain,g->stride,range,&callbacks);
}

void CGContextDrawLinearGradient(CGContextRef context,CGGradientRef gradient,CGPoint startPoint,CGPoint endPoint,CGGradientDrawingOptions options) {
   PDGradient *g=(PDGradient *)gradient;

   if(context==NULL || g==NULL)
    return;

   CGFunctionRef function=gradientFunction(g);
   CGShadingRef  shading=CGShadingCreateAxial(g->space,startPoint,endPoint,function,
     (options&kCGGradientDrawsBeforeStartLocation)!=0,(options&kCGGradientDrawsAfterEndLocation)!=0);

   CGContextDrawShading(context,shading);
   CGShadingRelease(shading);
   CGFunctionRelease(function);
}

void CGContextDrawRadialGradient(CGContextRef context,CGGradientRef gradient,CGPoint startCenter,CGFloat startRadius,CGPoint endCenter,CGFloat endRadius,CGGradientDrawingOptions options) {
   PDGradient *g=(PDGradient *)gradient;

   if(context==NULL || g==NULL)
    return;

   CGFunctionRef function=gradientFunction(g);
   CGShadingRef  shading=CGShadingCreateRadial(g->space,startCenter,startRadius,endCenter,endRadius,function,
     (options&kCGGradientDrawsBeforeStartLocation)!=0,(options&kCGGradientDrawsAfterEndLocation)!=0);

   CGContextDrawShading(context,shading);
   CGShadingRelease(shading);
   CGFunctionRelease(function);
}
