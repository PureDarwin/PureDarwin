// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// a layer-backed NSOpenGLView window: a legacy GL triangle that turns, shown through the frame the GL context presents
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <OpenGL/gl.h>

@interface TriView : NSOpenGLView {
    float angle;
}
@end

@implementation TriView
- (void)drawRect:(NSRect)dirty {
    NSRect b = [self bounds];

    [[self openGLContext] makeCurrentContext];
    glViewport(0, 0, (GLsizei)b.size.width, (GLsizei)b.size.height);
    glClearColor(0.05f, 0.1f, 0.35f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotatef(angle, 0, 0, 1);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0);
    glVertex2f(-0.6f, -0.5f);
    glColor3f(0, 1, 0);
    glVertex2f(0.6f, -0.5f);
    glColor3f(1, 1, 0);
    glVertex2f(0, 0.7f);
    glEnd();
    [[self openGLContext] flushBuffer];
}
- (void)step {
    angle += getenv("LAYERGL_STATIC") ? 0 : 15;
    fprintf(stderr, "LAYERGL angle %g\n", angle);
    [self setNeedsDisplay:YES];
}
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, 300, 320, 240)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
        [window setTitle:@"GL Window"];
        NSOpenGLPixelFormatAttribute attrs[] = { NSOpenGLPFADoubleBuffer, NSOpenGLPFAColorSize, 24, NSOpenGLPFAAlphaSize, 8, 0 };
        NSOpenGLPixelFormat *format = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
        TriView *view = [[TriView alloc] initWithFrame:NSMakeRect(0, 0, 320, 240) pixelFormat:format];

        [view setWantsLayer:YES];
        [window setContentView:view];
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        [NSTimer scheduledTimerWithTimeInterval:0.5 target:view selector:@selector(step) userInfo:nil repeats:YES];
        [NSApp run];
    }
    return 0;
}
