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

#import <Onyx2D/O2argb32f.h>

/*-------------------------------------------------------------------*//*!
* \brief	Applies paint, image drawing, masking and blending at pixel (x,y).
* \param	
* \return	
* \note		premultiplied blending formulas
			//src
			a = asrc
			r = rsrc
			//src over
			a = asrc + adst * (1-asrc)
			r = rsrc + rdst * (1-asrc)
			//dst over
			a = asrc * (1-adst) + adst
			r = rsrc * (1-adst) + adst
			//src in
			a = asrc * adst
			r = rsrc * adst
			//dst in
			a = adst * asrc
			r = rdst * asrc
			//multiply
			a = asrc + adst * (1-asrc)
			r = rsrc * (1-adst) + rdst * (1-asrc) + rsrc * rdst
			//screen
			a = asrc + adst * (1-asrc)
			r = rsrc + rdst - rsrc * rdst
			//darken
			a = asrc + adst * (1-asrc)
			r = MIN(rsrc + rdst * (1-asrc), rdst + rsrc * (1-adst))
			//lighten
			a = asrc + adst * (1-asrc)
			r = MAX(rsrc + rdst * (1-asrc), rdst + rsrc * (1-adst))
			//additive
			a = MIN(asrc+adst,1)
			r = rsrc + rdst
*//*-------------------------------------------------------------------*/




static inline float colorFromTemp(float c,float q,float p){
    if(6.0*c<1)
     c=p+(q-p)*6.0*c;
    else if(2.0*c<1)
     c=q;
    else if(3.0*c<2)
     c=p+(q-p)*((2.0/3.0)-c)*6.0;
    else
     c=p;
    return c;
}

static inline void HSLToRGB(float hue,float saturation,float luminance,float *redp,float *greenp,float *bluep) {
   float red=luminance,green=luminance,blue=luminance;

   if(saturation!=0){
    float p,q;

    if(luminance<0.5)
     q=luminance*(1+saturation);
    else
     q=luminance+saturation-(luminance*saturation);
    p=2*luminance-q;
    
    red=hue+1.0/3.0;
    if(red<0)
     red+=1.0;
    green=hue;
    if(green<0)
     green+=1.0;
    blue=hue-1.0/3.0;
    if(blue<0)
     blue+=1.0;
    
    red=colorFromTemp(red,q,p);
    green=colorFromTemp(green,q,p);
    blue=colorFromTemp(blue,q,p);
   }

   *redp=red;
   *greenp=green;
   *bluep=blue;
}

static inline void RGBToHSL(float r,float g,float b,float *huep,float *saturationp,float *luminancep) {
   float hue=0,saturation=0,luminance,min,max;

   max=MAX(r,MAX(g,b));
   min=MIN(r,MIN(g,b));
   if(max==min)
    hue=0;
   else if(max==r && g>=b)
    hue=60*((g-b)/(max-min));
   else if(max==r && g<b)
    hue=60*((g-b)/(max-min))+360;
   else if(max==g)
    hue=60*((b-r)/(max-min))+120;
   else if(max==b)
    hue=60*((r-g)/(max-min))+240;
    
   luminance=(max+min)/2.0;
   if(max==min)
    saturation=0;
   else if(luminance<=0.5)
    saturation=(max-min)/(max+min);
   else
    saturation=(max-min)/(2-(max+min));
    
   if(huep!=NULL)
    *huep=fmod(hue,360)/360.0;
   if(saturationp!=NULL)
    *saturationp=saturation;
   if(luminancep!=NULL)
    *luminancep=luminance;
}

void O2BlendSpanNormal_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = s.r + d.r * (1.0f - s.a);
    r.g = s.g + d.g * (1.0f - s.a);
    r.b = s.b + d.b * (1.0f - s.a);
    r.a = s.a + d.a * (1.0f - s.a);
    
    src[i]=r;
   }
}

void O2BlendSpanMultiply_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;

    r.r = s.r * (1.0f - d.a + d.r) + d.r * (1.0f - s.a);
    r.g = s.g * (1.0f - d.a + d.g) + d.g * (1.0f - s.a);
    r.b = s.b * (1.0f - d.a + d.b) + d.b * (1.0f - s.a);
    r.a = s.a + d.a * (1.0f - s.a);
    
    src[i]=r;
   }
}

void O2BlendSpanScreen_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = s.r + d.r - s.r*d.r;
    r.g = s.g + d.g - s.g*d.g;
    r.b = s.b + d.b - s.b*d.b;
    r.a = s.a + d.a * (1.0f - s.a);

    src[i]=r;
   }
}

// separable modes, the result of blending one unpremultiplied backdrop channel with one source channel
static inline float blendOverlayChannel(float cb,float cs){
   return cb<=0.5f?2*cb*cs:1-2*(1-cb)*(1-cs);
}

static inline float blendHardLightChannel(float cb,float cs){
   return cs<=0.5f?2*cb*cs:1-2*(1-cb)*(1-cs);
}

static inline float blendColorDodgeChannel(float cb,float cs){
   if(cb==0)
    return 0;
   return cs>=1.0f?1.0f:RI_MIN(1.0f,cb/(1.0f-cs));
}

static inline float blendColorBurnChannel(float cb,float cs){
   if(cb>=1.0f)
    return 1.0f;
   return cs<=0?0:1.0f-RI_MIN(1.0f,(1.0f-cb)/cs);
}

static inline float blendSoftLightChannel(float cb,float cs){
   if(cs<=0.5f)
    return cb-(1-2*cs)*cb*(1-cb);
   else {
    float g=cb<=0.25f?((16*cb-12)*cb+4)*cb:sqrtf(cb);

    return cb+(2*cs-1)*(g-cb);
   }
}

// source and backdrop are premultiplied, so the unpremultiplied colours are taken out for the blend
// function and the result goes back with the parts only one of them covers, as the PDF model composes it
static inline O2argb32f composeBlended(O2argb32f s,O2argb32f d,O2Float br,O2Float bg,O2Float bb){
   O2argb32f r;
   float both=s.a*d.a;

   r.r=s.r*(1.0f-d.a)+d.r*(1.0f-s.a)+both*br;
   r.g=s.g*(1.0f-d.a)+d.g*(1.0f-s.a)+both*bg;
   r.b=s.b*(1.0f-d.a)+d.b*(1.0f-s.a)+both*bb;
   r.a=s.a+d.a*(1.0f-s.a);
   return r;
}

#define SEPARABLE_BLEND(NAME,FUNCTION) \
void O2BlendSpan##NAME##_ffff(O2argb32f *src,O2argb32f *dst,int length){ \
   int i; \
   for(i=0;i<length;i++){ \
    O2argb32f s=src[i]; \
    O2argb32f d=dst[i]; \
    if(s.a<=0 || d.a<=0){ \
     src[i]=composeBlended(s,d,0,0,0); \
     continue; \
    } \
    float is=1.0f/s.a,id=1.0f/d.a; \
    src[i]=composeBlended(s,d,FUNCTION(d.r*id,s.r*is),FUNCTION(d.g*id,s.g*is),FUNCTION(d.b*id,s.b*is)); \
   } \
}

SEPARABLE_BLEND(Overlay,blendOverlayChannel)
SEPARABLE_BLEND(ColorDodge,blendColorDodgeChannel)
SEPARABLE_BLEND(ColorBurn,blendColorBurnChannel)
SEPARABLE_BLEND(HardLight,blendHardLightChannel)
SEPARABLE_BLEND(SoftLight,blendSoftLightChannel)

// non separable modes, with the luminosity and saturation functions of the PDF blend model
typedef struct { float r,g,b; } BlendRGB;

static inline float blendLum(BlendRGB c){
   return 0.3f*c.r+0.59f*c.g+0.11f*c.b;
}

static inline BlendRGB blendClipColor(BlendRGB c){
   float l=blendLum(c);
   float n=RI_MIN(c.r,RI_MIN(c.g,c.b));
   float x=RI_MAX(c.r,RI_MAX(c.g,c.b));

   if(n<0){
    c.r=l+(c.r-l)*l/(l-n);
    c.g=l+(c.g-l)*l/(l-n);
    c.b=l+(c.b-l)*l/(l-n);
   }
   if(x>1){
    c.r=l+(c.r-l)*(1-l)/(x-l);
    c.g=l+(c.g-l)*(1-l)/(x-l);
    c.b=l+(c.b-l)*(1-l)/(x-l);
   }
   return c;
}

static inline BlendRGB blendSetLum(BlendRGB c,float l){
   float delta=l-blendLum(c);

   c.r+=delta;
   c.g+=delta;
   c.b+=delta;
   return blendClipColor(c);
}

static inline float blendSat(BlendRGB c){
   return RI_MAX(c.r,RI_MAX(c.g,c.b))-RI_MIN(c.r,RI_MIN(c.g,c.b));
}

static inline BlendRGB blendSetSat(BlendRGB c,float sat){
   float *ch[3]={&c.r,&c.g,&c.b};
   float *t;
   int i,j;

   // order the channels so ch[0] is the smallest and ch[2] the largest
   for(i=0;i<2;i++)
    for(j=0;j<2-i;j++)
     if(*ch[j]>*ch[j+1]){
      t=ch[j];
      ch[j]=ch[j+1];
      ch[j+1]=t;
     }
   if(*ch[2]>*ch[0]){
    *ch[1]=(*ch[1]-*ch[0])*sat/(*ch[2]-*ch[0]);
    *ch[2]=sat;
   }
   else {
    *ch[1]=0;
    *ch[2]=0;
   }
   *ch[0]=0;
   return c;
}

#define NONSEPARABLE_BLEND(NAME,EXPRESSION) \
void O2BlendSpan##NAME##_ffff(O2argb32f *src,O2argb32f *dst,int length){ \
   int i; \
   for(i=0;i<length;i++){ \
    O2argb32f s=src[i]; \
    O2argb32f d=dst[i]; \
    if(s.a<=0 || d.a<=0){ \
     src[i]=composeBlended(s,d,0,0,0); \
     continue; \
    } \
    BlendRGB cs={s.r/s.a,s.g/s.a,s.b/s.a},cb={d.r/d.a,d.g/d.a,d.b/d.a},res; \
    res=EXPRESSION; \
    src[i]=composeBlended(s,d,res.r,res.g,res.b); \
   } \
}

NONSEPARABLE_BLEND(Hue,blendSetLum(blendSetSat(cs,blendSat(cb)),blendLum(cb)))
NONSEPARABLE_BLEND(Saturation,blendSetLum(blendSetSat(cb,blendSat(cs)),blendLum(cb)))
NONSEPARABLE_BLEND(Color,blendSetLum(cs,blendLum(cb)))
NONSEPARABLE_BLEND(Luminosity,blendSetLum(cb,blendLum(cs)))
void O2BlendSpanDarken_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = RI_MIN(s.r + d.r * (1.0f - s.a), d.r + s.r * (1.0f - d.a));
    r.g = RI_MIN(s.g + d.g * (1.0f - s.a), d.g + s.g * (1.0f - d.a));
    r.b = RI_MIN(s.b + d.b * (1.0f - s.a), d.b + s.b * (1.0f - d.a));
    r.a = s.a + d.a * (1.0f - s.a);
    src[i]=r;
   }
}
void O2BlendSpanLighten_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = RI_MAX(s.r + d.r * (1.0f - s.a), d.r + s.r * (1.0f - d.a));
    r.g = RI_MAX(s.g + d.g * (1.0f - s.a), d.g + s.g * (1.0f - d.a));
    r.b = RI_MAX(s.b + d.b * (1.0f - s.a), d.b + s.b * (1.0f - d.a));
    //although the statement below is equivalent to r.a = s.a + d.a * (1.0f - s.a)
    //in practice there can be a very slight difference because
    //of the max operation in the blending formula that may cause color to exceed alpha.
    //Because of this, we compute the result both ways and return the maximum.
    r.a = RI_MAX(s.a + d.a * (1.0f - s.a), d.a + s.a * (1.0f - d.a));
    src[i]=r;
   }
}
void O2BlendSpanDifference_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r=s.r+d.r-2*(RI_MIN(s.r*d.a,d.r*s.a));
    r.g=s.g+d.g-2*(RI_MIN(s.g*d.a,d.g*s.a));
    r.b=s.b+d.b-2*(RI_MIN(s.b*d.a,d.b*s.a));
    r.a = s.a + d.a * (1.0f - s.a);
    src[i]=r;
   }
}
void O2BlendSpanExclusion_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = (s.r * d.a + d.r * s.a - 2 * s.r * d.r) + s.r * (1 - d.a) + d.r * (1 - s.a);
    r.g = (s.g * d.a + d.g * s.a - 2 * s.g * d.g) + s.g * (1 - d.a) + d.g * (1 - s.a);
    r.b = (s.b * d.a + d.b * s.a - 2 * s.b * d.b) + s.b * (1 - d.a) + d.b * (1 - s.a);
    r.a = s.a + d.a * (1.0f - s.a);
    src[i]=r;
   }
}

void O2BlendSpanClear_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f r;
    
    r.r=0;
    r.g=0;
    r.b=0;
    r.a=0;

    src[i]=r;
   }
}

void O2BlendSpanCopy_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   // do nothing src already contains values
}


void O2BlendSpanSourceIn_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = s.r * d.a;
    r.g = s.g * d.a;
    r.b = s.b * d.a;
    r.a = s.a * d.a;
    src[i]=r;
   }
}
void O2BlendSpanSourceOut_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = s.r *(1.0- d.a);
    r.g = s.g * (1.0- d.a);
    r.b = s.b * (1.0- d.a);
    r.a = s.a * (1.0- d.a);
    src[i]=r;
   }
}
void O2BlendSpanSourceAtop_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = s.r*d.a+d.r*(1.0-s.a);
    r.g = s.g*d.a+d.g*(1.0-s.a);
    r.b = s.b*d.a+d.b*(1.0-s.a);
    r.a = s.a*d.a+d.a*(1.0-s.a);
    src[i]=r;
   }
}
void O2BlendSpanDestinationOver_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = s.r * (1.0f - d.a) + d.r;
    r.g = s.g * (1.0f - d.a) + d.g;
    r.b = s.b * (1.0f - d.a) + d.b;
    r.a = s.a * (1.0f - d.a) + d.a;

    src[i]=r;
   }
}
void O2BlendSpanDestinationIn_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = d.r * s.a;
    r.g = d.g * s.a;
    r.b = d.b * s.a;
    r.a = d.a * s.a;
    
    src[i]=r;
   }
}
void O2BlendSpanDestinationOut_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = d.r *(1.0- s.a);
    r.g = d.g * (1.0- s.a);
    r.b = d.b * (1.0- s.a);
    r.a = d.a * (1.0- s.a);

    src[i]=r;
   }
}

void O2BlendSpanDestinationAtop_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r=s.r*(1.0-d.a)+d.r*s.a;
    r.g=s.g*(1.0-d.a)+d.g*s.a;
    r.b=s.b*(1.0-d.a)+d.b*s.a;
    r.a=s.a*(1.0-d.a)+d.a*s.a;
    
    src[i]=r;
   }
}


void O2BlendSpanXOR_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r=s.r*(1.0-d.a)+d.r*(1.0-s.a);
    r.g=s.g*(1.0-d.a)+d.g*(1.0-s.a);
    r.b=s.b*(1.0-d.a)+d.b*(1.0-s.a);
    r.a=s.a*(1.0-d.a)+d.a*(1.0-s.a);
    
    src[i]=r;
   }
}

void O2BlendSpanPlusDarker_ffff(O2argb32f *src,O2argb32f *dst,int length){
   int i;

   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;

    // R = MAX(0, 1 - ((1 - D) + (1 - S))) on the premultiplied channels
    r.r=RI_MAX(0,s.r+d.r-1.0f);
    r.g=RI_MAX(0,s.g+d.g-1.0f);
    r.b=RI_MAX(0,s.b+d.b-1.0f);
    r.a=s.a+d.a*(1.0f-s.a);
    src[i]=r;
   }
}

void O2BlendSpanPlusLighter_ffff(O2argb32f *src,O2argb32f *dst,int length){
// Passes Visual Test
// Doc.s say: R = MIN(1, S + D). That works
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f s=src[i];
    O2argb32f d=dst[i];
    O2argb32f r;
    
    r.r = RI_MIN(s.r + d.r, 1.0f);
    r.g = RI_MIN(s.g + d.g, 1.0f);
    r.b = RI_MIN(s.b + d.b, 1.0f);
    r.a = RI_MIN(s.a + d.a, 1.0f);

    src[i]=r;
   }
}
