// camsnap.m - lists the cameras AVFoundation finds and their formats, captures frames, times them and saves one as a PNG
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// usage: camsnap -l                       list cameras and formats
//        camsnap [-d N] [-f N] [-r FPS] [-n FRAMES] [-p FORMAT] [-o FILE.png]
//   -d the camera's index, -f a format index from the list (the session preset otherwise), -r a frame rate it offers,
//   -n frames to take (30), -p the output pixel format as four characters (BGRA), -o where the last frame goes

#import "CaptureAPI.h"
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *fourcc(uint32_t c)
{
    static char s[5];
    s[0] = (char)(c >> 24); s[1] = (char)(c >> 16); s[2] = (char)(c >> 8); s[3] = (char)c; s[4] = 0;
    return s;
}

static NSArray *cameras(void)
{
    return [[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[ AVCaptureDeviceTypeExternal ] mediaType:AVMediaTypeVideo
                                                                     position:0] devices];
}

static void list(void)
{
    NSArray *devices = cameras();
    printf("%lu camera%s\n", (unsigned long)[devices count], [devices count] == 1 ? "" : "s");
    printf("default: %s\n", [[[AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo] localizedName] UTF8String] ?: "(none)");
    int i = 0;
    for (AVCaptureDevice *d in devices) {
        printf("%d: %s, %s, uid %s, model %s, type %s\n", i++, [[d localizedName] UTF8String], [[d manufacturer] UTF8String],
               [[d uniqueID] UTF8String], [[d modelID] UTF8String], [[d deviceType] UTF8String]);
        printf("   active %s\n", [[[d activeFormat] description] UTF8String]);
        int k = 0;
        for (AVCaptureDeviceFormat *f in [d formats]) {
            CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions([f formatDescription]);
            printf("   [%d] %s %dx%d fps", k++, fourcc(CMFormatDescriptionGetMediaSubType([f formatDescription])), dim.width, dim.height);
            for (AVFrameRateRange *r in [f videoSupportedFrameRateRanges])
                printf(" %.2f", [r maxFrameRate]);
            printf("\n");
        }
    }
}

@interface Grabber : NSObject {
@public
    int want, got;
    uint64_t first, last;
    CVPixelBufferRef keep;
    dispatch_semaphore_t done;
    CMTime firstPTS, lastPTS;
}
@end

@implementation Grabber
- (void)captureOutput:(AVCaptureOutput *)output didOutputSampleBuffer:(CMSampleBufferRef)buffer fromConnection:(AVCaptureConnection *)connection
{
    CVPixelBufferRef p = CMSampleBufferGetImageBuffer(buffer);
    uint64_t now = mach_absolute_time();
    if (got >= want || p == NULL)
        return;
    if (got == 0) {
        first = now;
        firstPTS = CMSampleBufferGetPresentationTimeStamp(buffer);
        printf("first frame: %zux%zu %s, %zu bytes a row\n", CVPixelBufferGetWidth(p), CVPixelBufferGetHeight(p),
               fourcc(CVPixelBufferGetPixelFormatType(p)), CVPixelBufferGetBytesPerRow(p));
    }
    last = now;
    lastPTS = CMSampleBufferGetPresentationTimeStamp(buffer);
    if (keep)
        CVPixelBufferRelease(keep);
    keep = CVPixelBufferRetain(p);
    if (++got == want)
        dispatch_semaphore_signal(done);
}
- (void)captureOutput:(AVCaptureOutput *)output didDropSampleBuffer:(CMSampleBufferRef)buffer fromConnection:(AVCaptureConnection *)connection
{
}
@end

// a BGRA buffer straight to an image, any other format through a conversion to BGRA on the way
static int savePNG(CVPixelBufferRef p, const char *path)
{
    if (CVPixelBufferGetPixelFormatType(p) != kCVPixelFormatType_32BGRA) {
        fprintf(stderr, "camsnap: PNG needs -p BGRA\n");
        return 1;
    }
    CVPixelBufferLockBaseAddress(p, kCVPixelBufferLock_ReadOnly);
    size_t w = CVPixelBufferGetWidth(p), h = CVPixelBufferGetHeight(p), stride = CVPixelBufferGetBytesPerRow(p);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(CVPixelBufferGetBaseAddress(p), w, h, 8, stride, space,
                                             kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst);
    CGImageRef image = ctx ? CGBitmapContextCreateImage(ctx) : NULL;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), false);
    CGImageDestinationRef dest = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
    int ok = 0;
    if (dest && image) {
        CGImageDestinationAddImage(dest, image, NULL);
        ok = CGImageDestinationFinalize(dest);
    }
    if (dest) CFRelease(dest);
    CFRelease(url);
    if (image) CGImageRelease(image);
    if (ctx) CGContextRelease(ctx);
    CGColorSpaceRelease(space);
    CVPixelBufferUnlockBaseAddress(p, kCVPixelBufferLock_ReadOnly);
    // the encoder can fail after Finalize says yes, so the file itself is checked
    unsigned char magic[4] = { 0 };
    FILE *check = ok ? fopen(path, "rb") : NULL;
    if (check) {
        ok = fread(magic, 1, 4, check) == 4 && magic[0] == 0x89 && magic[1] == 'P';
        fclose(check);
    } else {
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "camsnap: could not write %s\n", path);
        return 1;
    }
    printf("saved %s (%zux%zu)\n", path, w, h);
    return 0;
}

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    int device = 0, format = -1, frames = 30, c;
    double rate = 0;
    const char *out = NULL, *pixel = "BGRA";

    while ((c = getopt(argc, argv, "ld:f:r:n:p:o:")) != -1) {
        switch (c) {
        case 'l': list(); return 0;
        case 'd': device = atoi(optarg); break;
        case 'f': format = atoi(optarg); break;
        case 'r': rate = atof(optarg); break;
        case 'n': frames = atoi(optarg); break;
        case 'p': pixel = optarg; break;
        case 'o': out = optarg; break;
        default:
            fprintf(stderr, "usage: camsnap -l | [-d N] [-f N] [-r FPS] [-n FRAMES] [-p FORMAT] [-o FILE.png]\n");
            return 2;
        }
    }
    NSArray *devices = cameras();
    if (device < 0 || device >= (int)[devices count]) {
        fprintf(stderr, "camsnap: no camera %d (%lu found)\n", device, (unsigned long)[devices count]);
        return 1;
    }
    AVCaptureDevice *d = devices[device];
    AVCaptureSession *session = [AVCaptureSession new];
    if (format >= 0) {
        if (format >= (int)[[d formats] count]) {
            fprintf(stderr, "camsnap: no format %d\n", format);
            return 1;
        }
        AVCaptureDeviceFormat *f = [d formats][format];
        [d lockForConfiguration:NULL];
        [d setActiveFormat:f];
        for (AVFrameRateRange *r in [f videoSupportedFrameRateRanges])
            if (rate > 0 && [r maxFrameRate] > rate - 0.5 && [r maxFrameRate] < rate + 0.5)
                [d setActiveVideoMinFrameDuration:[r minFrameDuration]];
        [d unlockForConfiguration];
        [session setSessionPreset:AVCaptureSessionPresetInputPriority];
    }
    printf("camera %s, format %s\n", [[d localizedName] UTF8String], [[[d activeFormat] description] UTF8String]);

    NSError *error = nil;
    AVCaptureDeviceInput *input = [AVCaptureDeviceInput deviceInputWithDevice:d error:&error];
    if (!input || ![session canAddInput:input]) {
        fprintf(stderr, "camsnap: no input: %s\n", [[error description] UTF8String] ?: "");
        return 1;
    }
    [session addInput:input];
    AVCaptureVideoDataOutput *output = [[AVCaptureVideoDataOutput new] autorelease];
    uint32_t want = ((uint32_t)pixel[0] << 24) | ((uint32_t)pixel[1] << 16) | ((uint32_t)pixel[2] << 8) | (uint32_t)pixel[3];
    [output setVideoSettings:@{ (NSString *)kCVPixelBufferPixelFormatTypeKey : @(want) }];
    Grabber *g = [[Grabber new] autorelease];
    g->want = frames;
    g->done = dispatch_semaphore_create(0);
    [output setSampleBufferDelegate:g queue:dispatch_queue_create("camsnap", NULL)];
    [session addOutput:output];

    uint64_t start = mach_absolute_time();
    [session startRunning];
    long timedOut = dispatch_semaphore_wait(g->done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(frames / 2 + 10) * NSEC_PER_SEC));
    [session stopRunning];

    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    double toS = (double)tb.numer / tb.denom / 1e9;
    if (g->got == 0) {
        fprintf(stderr, "camsnap: no frames\n");
        return 1;
    }
    double span = (g->last - g->first) * toS;
    printf("%d frames%s, first after %.3f s, %.2f fps over %.3f s (by timestamps %.2f fps)\n", g->got, timedOut ? " (timed out)" : "",
           (g->first - start) * toS, g->got > 1 ? (g->got - 1) / span : 0.0, span,
           g->got > 1 ? (g->got - 1) / CMTimeGetSeconds(CMTimeSubtract(g->lastPTS, g->firstPTS)) : 0.0);
    int r = out ? savePNG(g->keep, out) : 0;
    [pool release];
    return r;
}
