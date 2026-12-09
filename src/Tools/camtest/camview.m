// camview.m - a window that lists the cameras and shows the chosen one live through a preview layer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import "CaptureAPI.h"

@interface CamView : NSObject <NSApplicationDelegate> {
    NSWindow *_window;
    NSPopUpButton *_cameras;
    NSTextField *_status;
    NSView *_video;
    AVCaptureSession *_session;
    AVCaptureVideoPreviewLayer *_preview;
    NSArray *_devices;
}
@end

@implementation CamView

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 680, 440)
                                          styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                            backing:NSBackingStoreBuffered defer:NO];
    [_window setTitle:@"Cameras"];
    NSView *content = [_window contentView];
    _cameras = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(10, 404, 360, 26) pullsDown:NO];
    [_cameras setAutoresizingMask:NSViewMinYMargin];
    [_cameras setTarget:self];
    [_cameras setAction:@selector(pick:)];
    [content addSubview:_cameras];
    _status = [[NSTextField alloc] initWithFrame:NSMakeRect(380, 408, 290, 20)];
    [_status setEditable:NO];
    [_status setBordered:NO];
    [_status setDrawsBackground:NO];
    [_status setAutoresizingMask:NSViewMinYMargin | NSViewWidthSizable];
    [content addSubview:_status];
    _video = [[NSView alloc] initWithFrame:NSMakeRect(10, 10, 660, 386)];
    [_video setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [_video setWantsLayer:YES];
    [content addSubview:_video];
    [self reload];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)reload
{
    [_devices release];
    _devices = [[[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[ AVCaptureDeviceTypeExternal ]
                                                                         mediaType:AVMediaTypeVideo position:0] devices] retain];
    [_cameras removeAllItems];
    for (AVCaptureDevice *d in _devices)
        [_cameras addItemWithTitle:[d localizedName]];
    if ([_devices count] == 0) {
        [_cameras addItemWithTitle:@"No cameras"];
        [_cameras setEnabled:NO];
        [_status setStringValue:@""];
        return;
    }
    [self pick:_cameras];
}

- (void)pick:(id)sender
{
    NSInteger i = [_cameras indexOfSelectedItem];
    if (i < 0 || i >= (NSInteger)[_devices count])
        return;
    AVCaptureDevice *d = _devices[i];
    [_session stopRunning];
    [_preview removeFromSuperlayer];
    [_preview setSession:nil];
    [_preview release];
    [_session release];
    _session = [AVCaptureSession new];
    AVCaptureDeviceInput *input = [AVCaptureDeviceInput deviceInputWithDevice:d error:NULL];
    if (input && [_session canAddInput:input])
        [_session addInput:input];
    _preview = [[AVCaptureVideoPreviewLayer layerWithSession:_session] retain];
    [_preview setVideoGravity:AVLayerVideoGravityResizeAspect];
    [_preview setFrame:[[_video layer] bounds]];
    [_preview setAutoresizingMask:kCALayerWidthSizable | kCALayerHeightSizable];
    [[_video layer] addSublayer:_preview];
    [_session startRunning];
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions([[d activeFormat] formatDescription]);
    uint32_t p = CMFormatDescriptionGetMediaSubType([[d activeFormat] formatDescription]);
    [_status setStringValue:[NSString stringWithFormat:@"%dx%d %c%c%c%c", dim.width, dim.height, (char)(p >> 24), (char)(p >> 16),
                                                       (char)(p >> 8), (char)p]];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }

- (void)applicationWillTerminate:(NSNotification *)note { [_session stopRunning]; }

@end

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    [app setDelegate:[CamView new]];
    [app run];
    [pool release];
    return 0;
}
