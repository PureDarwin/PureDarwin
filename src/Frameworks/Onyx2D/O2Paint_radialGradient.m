/*------------------------------------------------------------------------
 *
 * Derivative of the OpenVG 1.0.1 Reference Implementation
 * -------------------------------------
 *
 * Copyright (c) 2007 The Khronos Group Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and /or associated documentation files
 * (the "Materials "), to deal in the Materials without restriction,
 * including without limitation the rights to use, copy, modify, merge,
 * publish, distribute, sublicense, and/or sell copies of the Materials,
 * and to permit persons to whom the Materials are furnished to do so,
 * subject to the following conditions: 
 *
 * The above copyright notice and this permission notice shall be included 
 * in all copies or substantial portions of the Materials. 
 *
 * THE MATERIALS ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE MATERIALS OR
 * THE USE OR OTHER DEALINGS IN THE MATERIALS.
 *
 *-------------------------------------------------------------------*/
#import <Onyx2D/O2Paint_radialGradient.h>
#import <Onyx2D/O2Shading.h>

@implementation O2Paint_radialGradient

// two circle model: t is the largest value whose circle c0+t*(c1-c0), r0+t*(r1-r0) passes through the point
// with a radius of zero or more, NO when no circle in the extended range covers it
static BOOL O2PaintRadialGradient(O2Paint_radialGradient *self,O2Float *t,O2Float x,O2Float y) {
   O2Point p=O2PointApplyAffineTransform(O2PointMake(x,y),self->m_surfaceToPaintMatrix);
   O2Float cdx=self->_endPoint.x-self->_startPoint.x,cdy=self->_endPoint.y-self->_startPoint.y;
   O2Float pdx=p.x-self->_startPoint.x,pdy=p.y-self->_startPoint.y;
   O2Float r0=self->_startRadius,dr=self->_endRadius-r0;
   O2Float a=cdx*cdx+cdy*cdy-dr*dr;
   O2Float b=pdx*cdx+pdy*cdy+r0*dr;
   O2Float c=pdx*pdx+pdy*pdy-r0*r0;
   O2Float cand[2];
   int     n=0,i;

   if(fabs(a)<1e-6f){
    if(b==0.0f)
     return NO;
    cand[n++]=c/(2.0f*b);
   }
   else {
    O2Float disc=b*b-a*c;

    if(disc<0.0f)
     return NO;
    disc=sqrt(disc);
    O2Float t1=(b+disc)/a,t2=(b-disc)/a;
    cand[n++]=RI_MAX(t1,t2);
    cand[n++]=RI_MIN(t1,t2);
   }

   for(i=0;i<n;i++){
    O2Float v=cand[i];

    if(r0+v*dr<0.0f)
     continue;
    if(v<0.0f){
     if(!self->_extendStart) continue;
     v=0.0f;
    }
    else if(v>1.0f){
     if(!self->_extendEnd) continue;
     v=1.0f;
    }
    *t=v;
    return YES;
   }
   return NO;
}


ONYX2D_STATIC_INLINE O2argb32f radialGradientColorAt(O2Paint_radialGradient *self,int x,int y,int *skip){
   O2argb32f result;
   
   O2Float g;

   if(!O2PaintRadialGradient(self,&g,x+0.5f,y+0.5f)){
    *skip=1;
    return O2argb32fInit(0,0,0,0);
   }
   result = O2PaintColorRamp(self,g,0.0f,skip);

   return result;
}

ONYX2D_STATIC int radial_span_largb8u_PRE(O2Paint *selfX,int x,int y,O2argb8u *span,int length){
   O2Paint_radialGradient *self=(O2Paint_radialGradient *)selfX;
   int i;
   int previous=-1;
   
   for(i=0;i<length;i++,x++){
    int skip=0;
    O2argb32f value=radialGradientColorAt(self,x,y,&skip);
    
    if(skip!=previous){
     if(previous==-1)
      previous=skip;
     else
      return (previous==1)?-i:i;
    }
    
    span[i]=O2argb8uFromO2argb32f(value);
   }
   return (previous==1)?-length:length;
}

ONYX2D_STATIC int radial_span_largb32f_PRE(O2Paint *selfX,int x,int y,O2argb32f *span,int length){
   O2Paint_radialGradient *self=(O2Paint_radialGradient *)selfX;
   int i;
   int previous=-1;
   
   for(i=0;i<length;i++,x++){
    int skip=0;
    O2argb32f value=radialGradientColorAt(self,x,y,&skip);
    
    if(skip!=previous){
     if(previous==-1)
      previous=skip;
     else
      return (previous==1)?-i:i;
    }
    
    span[i]=value;
   }
   return (previous==1)?-length:length;
}

-initWithShading:(O2Shading *)shading deviceTransform:(O2AffineTransform)deviceTransform {
   [super initWithShading:shading deviceTransform:deviceTransform numberOfSamples:1024];
   _paint_largb8u_PRE=radial_span_largb8u_PRE;
   _paint_largb32f_PRE=radial_span_largb32f_PRE;
   _startRadius=[shading startRadius];
   _endRadius=[shading endRadius];

   return self;
}

-(size_t)rampStops:(const GradientStop **)stops focus:(O2Point *)focus center:(O2Point *)center radius:(O2Float *)radius matrix:(O2AffineTransform *)matrix {
   *stops=_colorStops;
   *focus=_startPoint;
   *center=_endPoint;
   *radius=_endRadius;
   *matrix=m_surfaceToPaintMatrix;
   return _numberOfColorStops;
}

@end
