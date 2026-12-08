/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#include <stdio.h>
#import <CoreGraphics/CGDataProvider.h>
#import <Onyx2D/O2DataProvider.h>

CGDataProviderRef CGDataProviderRetain(CGDataProviderRef provider) {
   return O2DataProviderRetain(provider);
}

void CGDataProviderRelease(CGDataProviderRef provider) {
   return O2DataProviderRelease(provider);
}

// the file is read whole, a provider for a missing or unreadable file is NULL
CGDataProviderRef CGDataProviderCreateWithURL(CFURLRef url) {
   char path[4096];
   FILE *file;
   long size;
   CFMutableDataRef data;
   CGDataProviderRef result;

   if(url==NULL || !CFURLGetFileSystemRepresentation(url,true,(UInt8 *)path,sizeof(path)))
    return NULL;
   if((file=fopen(path,"rb"))==NULL)
    return NULL;
   if(fseek(file,0,SEEK_END)!=0 || (size=ftell(file))<0 || fseek(file,0,SEEK_SET)!=0){
    fclose(file);
    return NULL;
   }
   data=CFDataCreateMutable(NULL,size);
   CFDataSetLength(data,size);
   if(size>0 && fread(CFDataGetMutableBytePtr(data),1,size,file)!=(size_t)size){
    fclose(file);
    CFRelease(data);
    return NULL;
   }
   fclose(file);
   result=CGDataProviderCreateWithCFData(data);
   CFRelease(data);
   return result;
}

CGDataProviderRef CGDataProviderCreateWithCFData(CFDataRef data) {
   return O2DataProviderCreateWithCFData(data);
}

COREGRAPHICS_EXPORT CGDataProviderRef CGDataProviderCreateWithData(void *info,const void *data,size_t size,CGDataProviderReleaseDataCallback releaseCallback) {
   return O2DataProviderCreateWithData(info,data,size,releaseCallback);
}

COREGRAPHICS_EXPORT CFDataRef CGDataProviderCopyData(CGDataProviderRef self) {
   return (CFDataRef)O2DataProviderCopyData(self);
}

// a sequential provider is read to the end once, the image decoders here want the whole buffer anyway
COREGRAPHICS_EXPORT CGDataProviderRef CGDataProviderCreateSequential(void *info,const CGDataProviderSequentialCallbacks *callbacks) {
   CFMutableDataRef data;
   CGDataProviderRef result;
   uint8_t buffer[65536];
   size_t count;

   if(callbacks==NULL || callbacks->getBytes==NULL)
    return NULL;
   data=CFDataCreateMutable(kCFAllocatorDefault,0);
   if(callbacks->rewind!=NULL)
    callbacks->rewind(info);
   while((count=callbacks->getBytes(info,buffer,sizeof(buffer)))>0)
    CFDataAppendBytes(data,buffer,count);
   if(callbacks->releaseInfo!=NULL)
    callbacks->releaseInfo(info);
   result=CGDataProviderCreateWithCFData(data);
   CFRelease(data);
   return result;
}
