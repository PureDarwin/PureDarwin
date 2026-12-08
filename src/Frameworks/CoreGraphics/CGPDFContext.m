/* Copyright (c) 2009 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files(the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <CoreGraphics/CGPDFContext.h>
#import <Onyx2D/O2PDFContext.h>
#include <string.h>

const CFStringRef kCGPDFContextTitle=(CFStringRef)@"kCGPDFContextTitle";

CGContextRef CGPDFContextCreate(CGDataConsumerRef consumer,const CGRect *mediaBox,CFDictionaryRef auxiliaryInfo) {
   return [[O2PDFContext alloc] initWithConsumer:consumer mediaBox:mediaBox auxiliaryInfo:(NSDictionary *)auxiliaryInfo];
}

COREGRAPHICS_EXPORT void CGPDFContextClose(CGContextRef self) {
   [self close];
}

const CFStringRef kCGPDFContextCreator=(CFStringRef)@"kCGPDFContextCreator";

void CGPDFContextSetURLForRect(CGContextRef self,CFURLRef url,CGRect rect) {
   if([(id)self isKindOfClass:[O2PDFContext class]])
    [(O2PDFContext *)self setURL:(NSURL *)url forRect:rect];
}

void CGPDFContextSetDestinationForRect(CGContextRef self,CFStringRef name,CGRect rect) {
   if([(id)self isKindOfClass:[O2PDFContext class]])
    [(O2PDFContext *)self setDestination:(NSString *)name forRect:rect];
}

void CGPDFContextAddDestinationAtPoint(CGContextRef self,CFStringRef name,CGPoint point) {
   if([(id)self isKindOfClass:[O2PDFContext class]])
    [(O2PDFContext *)self addDestination:(NSString *)name atPoint:point];
}

const CFStringRef kCGPDFContextMediaBox=(CFStringRef)@"MediaBox";

// the page's media box comes from the page info as a CFData holding a CGRect, else US Letter: the box given at
// context creation is not kept by the PDF context
void CGPDFContextBeginPage(CGContextRef self,CFDictionaryRef pageInfo) {
   CFDataRef data=pageInfo!=NULL ? (CFDataRef)CFDictionaryGetValue(pageInfo,kCGPDFContextMediaBox) : NULL;
   CGRect    box=CGRectMake(0,0,612,792);

   if(data!=NULL && CFGetTypeID(data)==CFDataGetTypeID() && CFDataGetLength(data)==sizeof(box))
    memcpy(&box,CFDataGetBytePtr(data),sizeof(box));
   CGContextBeginPage(self,&box);
}

void CGPDFContextEndPage(CGContextRef self) {
   CGContextEndPage(self);
}
