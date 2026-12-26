// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// the CAMetalLayer swapchain and MTKView for PureDarwin over darling-metal: a VkSurfaceKHR on the executor's instance (from a GLFW window, or a Wayland subsurface of an AppKit window)
// and IndiumKit::Layer (indium-pd's pdmtl swapchain) behind it. MRC, like darling-metal
#import <MetalKit/MTKView.h>
#import <QuartzCore/CAMetalLayer.h>

#import <Metal/MTLDeviceInternal.h>
#import <Metal/MTLDrawableInternal.h>
#import <Metal/MTLTextureInternal.h>
#import <WindowServer/rpc.h>

#define GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <indium-kit/indium-kit.hpp>
#include <indium/pd-layer.hpp>
#include <indium/indium.private.hpp>

#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <thread>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

// vulkan_wayland.h without wayland-client.h: the handles only pass through
struct wl_display;
struct wl_surface;
#include <vulkan/vulkan_wayland.h>

@interface CAMetalDrawableInternal : MTLDrawableInternal <CAMetalDrawable>
- (instancetype)initWithKitDrawable:(std::shared_ptr<IndiumKit::Drawable>)drawable layer:(CAMetalLayer *)layer;
- (void)_pdUseTexture:(id<MTLTexture>)texture;
@end

@implementation CAMetalDrawableInternal {
  id<MTLTexture> _texture;
  CAMetalLayer *_layer;
}

- (instancetype)initWithKitDrawable:(std::shared_ptr<IndiumKit::Drawable>)drawable layer:(CAMetalLayer *)layer {
  if (!(self = [super initWithDrawable:drawable]))
    return nil;
  _layer = [layer retain];
  _texture = [[MTLTextureInternal alloc] initWithTexture:drawable->texture()
                                                  device:layer.device
                                         resourceOptions:MTLResourceStorageModePrivate];
  return self;
}

- (void)dealloc {
  [_texture release];
  [_layer release];
  [super dealloc];
}

- (id<MTLTexture>)texture {
  return _texture;
}

// an offscreen drawable hands out the layer's own texture object, which knows its IOSurface
- (void)_pdUseTexture:(id<MTLTexture>)texture {
  [_texture release];
  _texture = [texture retain];
}

- (CAMetalLayer *)layer {
  return _layer;
}

@end

// a Wayland surface on Metal's instance, through the loader or driver Metal itself opened: an app may have
// brought its own libvulkan (MoltenVK apps do), which a dlopen by name would find instead
static VkSurfaceKHR wayland_surface(void *display, void *surface) {
  static PFN_vkCreateWaylandSurfaceKHR create;
  VkWaylandSurfaceCreateInfoKHR ci = { VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR };
  VkSurfaceKHR s = VK_NULL_HANDLE;

  Indium::ensureStarted();
  if (!create && Indium::globalGetInstanceProcAddr)
    create = (PFN_vkCreateWaylandSurfaceKHR)Indium::globalGetInstanceProcAddr(Indium::globalInstance, "vkCreateWaylandSurfaceKHR");
  ci.display = (struct wl_display *)display, ci.surface = (struct wl_surface *)surface;
  if (!create || create(Indium::globalInstance, &ci, NULL, &s) != VK_SUCCESS)
    return VK_NULL_HANDLE;
  return s;
}

// an xcb surface on Metal's instance, for a child X window on the process's own connection. The structure is
// the extension's, written here so the file needs no xcb headers
struct PDXcbSurfaceCreateInfo {
  VkStructureType sType;
  const void *pNext;
  VkFlags flags;
  void *connection;
  uint32_t window;
};
typedef VkResult (*PDCreateXcbSurface)(VkInstance, const PDXcbSurfaceCreateInfo *, const VkAllocationCallbacks *, VkSurfaceKHR *);

// Vulkan's xcb surface gets a connection of its own, opened with the process's libxcb: the window server's is a different copy
// of the library, whose connection another copy must not be handed. The child window it presents into is on the same
// server, which is all a window needs to be usable from any connection
static void *vulkan_x11_connection(void) {
  static void *connection;
  static dispatch_once_t once;

  dispatch_once(&once, ^{
    void *lib = dlopen("/usr/lib/libxcb.1.dylib", RTLD_NOW | RTLD_LOCAL);
    auto connect = lib ? (void *(*)(const char *, int *))dlsym(lib, "xcb_connect") : nullptr;
    auto failed = lib ? (int (*)(void *))dlsym(lib, "xcb_connection_has_error") : nullptr;
    int screen = 0;

    if (connect && (connection = connect(NULL, &screen)) && failed && failed(connection))
      connection = NULL;
  });
  return connection;
}

static VkSurfaceKHR xcb_surface(void *connection, unsigned long window) {
  static PDCreateXcbSurface create;
  PDXcbSurfaceCreateInfo ci = { VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR };
  VkSurfaceKHR s = VK_NULL_HANDLE;

  Indium::ensureStarted();
  if (!create && Indium::globalGetInstanceProcAddr)
    create = (PDCreateXcbSurface)Indium::globalGetInstanceProcAddr(Indium::globalInstance, "vkCreateXcbSurfaceKHR");
  if (!(connection = vulkan_x11_connection()))
    return VK_NULL_HANDLE;
  ci.connection = connection, ci.window = (uint32_t)window;
  if (!create || create(Indium::globalInstance, &ci, NULL, &s) != VK_SUCCESS)
    return VK_NULL_HANDLE;
  return s;
}

// a drawable of a layer in no window: a texture over an IOSurface when it can be, presenting it makes the
// surface the layer's contents so a CARenderer tree (a compositor's layers) shows it
class OffscreenDrawable: public IndiumKit::Drawable {
public:
  OffscreenDrawable(std::shared_ptr<Indium::Texture> texture, CAMetalLayer *layer, id surface)
      : _texture(texture), _layer([layer retain]), _surface([surface retain]) {}
  ~OffscreenDrawable() { [_layer release], [_surface release]; }
  std::shared_ptr<Indium::Texture> texture() override { return _texture; }
  void present() override {
    if (_surface && _layer.contents != _surface) _layer.contents = _surface;
  }

private:
  std::shared_ptr<Indium::Texture> _texture;
  CAMetalLayer *_layer;
  id _surface;
};

// a BGRA IOSurface the size of the drawable, nil without IOSurface.framework
static id newOffscreenSurface(NSUInteger width, NSUInteger height) {
  static auto create = (id (*)(NSDictionary *))dlsym(RTLD_DEFAULT, "IOSurfaceCreate");
  if (!create) {
    dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_LAZY | RTLD_GLOBAL);
    create = (id (*)(NSDictionary *))dlsym(RTLD_DEFAULT, "IOSurfaceCreate");
  }
  if (!create) return nil;
  NSDictionary *props = @{ @"IOSurfaceWidth": @(width), @"IOSurfaceHeight": @(height), @"IOSurfaceBytesPerElement": @4,
                           @"IOSurfaceBytesPerRow": @(width * 4), @"IOSurfacePixelFormat": @((unsigned)'BGRA') };
  return create(props);
}

@interface NSObject (PDSurfaceTextures)
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)d iosurface:(id)surface plane:(NSUInteger)plane;
- (id)iosurface;
@end

static char offscreenKey;
// the executor airjitd chose, which is OpenGL when forced to or when there is no Vulkan device
extern "C" int pd_gl_enabled(void) __attribute__((weak_import));
static bool glBackend() {
  static int on=-1;
  if (on<0) {
    const char *e=getenv("AIRJITD_OPENGL");
    on=pd_gl_enabled?pd_gl_enabled()!=0:(e && *e && strcmp(e,"0"));
  }
  return on;
}
static int presentAppKitFrame(void *context,const void *pixels,int w,int h,int pitch) {
  static auto present=(int (*)(void *,const void *,int,int,int))dlsym(RTLD_DEFAULT,"_windowServerPresentFrame");
  return present?present(context,pixels,w,h,pitch):-1;
}
static void *acquireAppKitFrame(void *context,int w,int h,int *pitch) {
  static auto acquire=(void *(*)(void *,int,int,int *))dlsym(RTLD_DEFAULT,"_windowServerAcquireFrame");
  void *frame=acquire?acquire(context,w,h,pitch):nullptr;
  static int calls;
  if (getenv("PD_WS_TRACE") && calls++<6)
    fprintf(stderr,"PD-WS acquire frame %dx%d symbol %d -> %p\n",w,h,acquire!=nullptr,frame);
  return frame;
}
static int commitAppKitFrame(void *context,void *pixels,int w,int h) {
  static auto commit=(int (*)(void *,void *,int,int))dlsym(RTLD_DEFAULT,"_windowServerCommitFrame");
  return commit?commit(context,pixels,w,h):-1;
}
static void cancelAppKitFrame(void *context,void *pixels) {
  static auto cancel=(void (*)(void *,void *))dlsym(RTLD_DEFAULT,"_windowServerCancelFrame");
  if (cancel) cancel(context,pixels);
}


// the swapchain behind QuartzCore's CAMetalLayer: QuartzCore loads MetalKit and makes one per attached layer
@interface PDMetalLayerBackend : NSObject
@end

@interface NSObject (PDWindowVisibility)
- (id)windowWithWindowNumber:(NSInteger)number;
- (BOOL)isVisible;
@end

@implementation PDMetalLayerBackend {
  CAMetalLayer *_layer; // owns this backend, not retained
  GLFWwindow *_window;
  VkSurfaceKHR _surface;
  std::shared_ptr<IndiumKit::Layer> _kit;
  bool _kitFailed;
  id<MTLDevice> _device;
  MTLPixelFormat _pixelFormat;
  CGSize _size;
  // AppKit windows: the subsurface and the window it belongs to
  NSInteger _windowNumber;
  void *_wlSurface, *_wlSubsurface, *_framePresenter;
  // on an X display the child window, which stands where the subsurface does
  unsigned long _x11Child;
  CGPoint _x11Origin;
}

// one texture per layer, remade when the layer's device, format or size changes
+ (id<CAMetalDrawable>)offscreenDrawableForLayer:(CAMetalLayer *)layer {
  id<MTLDevice> device = layer.device;
  CGSize size = layer.drawableSize;
  MTLPixelFormat format = layer.pixelFormat ? layer.pixelFormat : MTLPixelFormatBGRA8Unorm;
  MTLTextureInternal *t = objc_getAssociatedObject(layer, &offscreenKey);

  if (!device)
    return nil;
  if (size.width < 1 || size.height < 1)
    size = CGSizeMake(1, 1);
  if (!t || t.device != device || t.pixelFormat != format || t.width != (NSUInteger)size.width ||
      t.height != (NSUInteger)size.height) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)size.width
                                                                                 height:(NSUInteger)size.height mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    t = nil;
    if (format == MTLPixelFormatBGRA8Unorm) {
      id surface = newOffscreenSurface(d.width, d.height);
      if (surface) t = (MTLTextureInternal *)[(id)device newTextureWithDescriptor:d iosurface:surface plane:0];
      [surface release];
    }
    if (!t) {
      d.storageMode = MTLStorageModePrivate;
      t = (MTLTextureInternal *)[device newTextureWithDescriptor:d];
    }
    if (!t)
      return nil;
    objc_setAssociatedObject(layer, &offscreenKey, t, OBJC_ASSOCIATION_RETAIN);
    [t release];
  }
  CAMetalDrawableInternal *d = [[CAMetalDrawableInternal alloc]
      initWithKitDrawable:std::make_shared<OffscreenDrawable>(t.texture, layer, [(id)t iosurface]) layer:layer];
  [d _pdUseTexture:t];
  return [d autorelease];
}

- (instancetype)initWithGLFWWindow:(void *)window layer:(CAMetalLayer *)layer {
  int w, h;

  if (!(self = [super init]))
    return nil;
  _layer = layer, _pixelFormat = MTLPixelFormatBGRA8Unorm;
  _window = (GLFWwindow *)window;
  Indium::ensureStarted();
  if (!glBackend() && (!Indium::globalInstance ||
      glfwCreateWindowSurface(Indium::globalInstance, _window, NULL, &_surface) != VK_SUCCESS)) {
    fprintf(stderr, "CAMetalLayer: no Vulkan surface for the window (did Metal load with surface extensions?)\n");
    [self release];
    return nil;
  }
  glfwGetFramebufferSize(_window, &w, &h);
  _size.width = w, _size.height = h;
  return self;
}

- (instancetype)initWithWindowNumber:(NSInteger)window origin:(CGPoint)origin size:(CGSize)size layer:(CAMetalLayer *)layer {
  void *display = _windowServerWaylandDisplay();
  void *xconn = display ? NULL : _windowServerX11Connection();

  if (!(self = [super init]))
    return nil;
  _layer = layer, _pixelFormat = MTLPixelFormatBGRA8Unorm;
  _windowNumber = window, _size = size;
  // on an X display: a child X window of the window, presented into through DRI3 by an xcb surface
  if (xconn) {
    _x11Child = _windowServerX11CreateChild((int)window, (int)origin.x, (int)origin.y, (int)size.width, (int)size.height);
    if (!_x11Child || glBackend() || !(_surface = xcb_surface(xconn, _x11Child))) {
      fprintf(stderr, "CAMetalLayer: no X11 child window for window %ld\n", (long)window);
      [self release];
      return nil;
    }
    _wlSubsurface = (void *)_x11Child;
    _x11Origin = origin;
    return self;
  }
  if (!display || !(_wlSurface = _windowServerCreateSubsurface((int)window, (int)origin.x, (int)origin.y, &_wlSubsurface)) ||
      (!glBackend() && !(_surface = wayland_surface(display, _wlSurface)))) {
    fprintf(stderr, "CAMetalLayer: no Wayland subsurface for window %ld\n", (long)window);
    [self release];
    return nil;
  }
  if (glBackend()) {
    auto create=(void *(*)(void *))dlsym(RTLD_DEFAULT,"_windowServerCreateFramePresenter");
    if (!create || !(_framePresenter=create(_wlSurface))) { [self release]; return nil; }
  }
  return self;
}

- (void)dealloc {
  _kit.reset();
  [_device release];
  if (_framePresenter) {
    auto destroy=(void (*)(void *))dlsym(RTLD_DEFAULT,"_windowServerDestroyFramePresenter");
    if (destroy) destroy(_framePresenter);
  }
  if (_wlSurface)
    _windowServerDestroySubsurface(_wlSurface, _wlSubsurface);
  else if (_x11Child)
    _windowServerDestroySubsurface(NULL, (void *)_x11Child);
  [super dealloc];
}

- (CGSize)surfaceSize {
  return _size;
}

- (void)setWindowOrigin:(CGPoint)origin {
  _x11Origin = origin;
  if (_wlSubsurface)
    _windowServerMoveSubsurface((int)_windowNumber, _wlSubsurface, (int)origin.x, (int)origin.y);
}

// the layer takes the subsurface over for a Vulkan surface of its own, this backend stops presenting and forgets it
- (void *)relinquishWaylandSurface:(void **)subsurface {
  void *surface = _wlSurface;

  _kit.reset();
  if (subsurface)
    *subsurface = _wlSubsurface;
  _wlSurface = _wlSubsurface = NULL;
  return surface;
}

// the layer's child window and swapchain remade at a new size; the old swapchain and window go on a thread of their own,
// which may wait on the old window for a long time
- (BOOL)_remakeX11ChildAtSize:(CGSize)size {
  unsigned long child = _windowServerX11CreateChild((int)_windowNumber, (int)_x11Origin.x, (int)_x11Origin.y, (int)size.width, (int)size.height);
  void *xconn = _windowServerX11Connection();
  static const bool trace = getenv("PD_CAMETAL_TRACE") != NULL;

  if (trace)
    fprintf(stderr, "CAMetalLayer backend %p: new child 0x%lx at %gx%g, making its surface\n", (void *)self, child, size.width, size.height);
  VkSurfaceKHR surface = child && xconn ? xcb_surface(xconn, child) : VK_NULL_HANDLE;
  std::shared_ptr<IndiumKit::Layer> kit;

  if (trace)
    fprintf(stderr, "CAMetalLayer backend %p: surface %p, making its swapchain\n", (void *)self, (void *)surface);
  if (surface)
    kit = IndiumKit::Layer::make(surface, ((MTLDeviceInternal *)_device).device, (size_t)size.width, (size_t)size.height);
  if (!kit) {
    if (child)
      _windowServerDestroySubsurface(NULL, (void *)child);
    return NO;
  }
  std::shared_ptr<IndiumKit::Layer> oldKit = _kit;
  unsigned long oldChild = _x11Child;

  _kit = kit, _surface = surface, _x11Child = child, _wlSubsurface = (void *)child;
  if (_pixelFormat != MTLPixelFormatBGRA8Unorm)
    _kit->setPixelFormat((Indium::PixelFormat)_pixelFormat);
  std::thread([oldKit, oldChild]() mutable {
    oldKit.reset();
    _windowServerDestroySubsurface(NULL, (void *)oldChild);
  }).detach();
  return YES;
}

// a new device or size is a new swapchain, a new format only changes the views onto it
- (void)configureDevice:(id)device pixelFormat:(NSUInteger)format size:(CGSize)size {
  BOOL rebuild = device != _device || size.width != _size.width || size.height != _size.height;
  if (rebuild || format != (NSUInteger)_pixelFormat)
    _kitFailed = false;
  // on an X display a new size is a new child window with a swapchain of its own: waiting for the old swapchain to
  // finish with its window can take as long as the X server's present events take, which after a resize can be forever
  BOOL sizeOnly = rebuild && _x11Child && _kit && device == _device;

  if (size.width > 0 && size.height > 0)
    _size = size;

  if (device != _device) {
    [device retain];
    [_device release];
    _device = device;
  }
  static const bool trace = getenv("PD_CAMETAL_TRACE") != NULL;

  if (trace)
    fprintf(stderr, "CAMetalLayer backend %p: configure %gx%g rebuild %d kit %p child 0x%lx\n", (void *)self, size.width, size.height,
            (int)rebuild, (void *)_kit.get(), _x11Child);
  if (sizeOnly) {
    if (size.width > 0 && size.height > 0 && [self _remakeX11ChildAtSize:size] && trace)
      fprintf(stderr, "CAMetalLayer backend %p: child 0x%lx at %gx%g\n", (void *)self, _x11Child, size.width, size.height);
  } else if (rebuild || (!_kit && !_kitFailed)) {
    _kit.reset();
    if (trace)
      fprintf(stderr, "CAMetalLayer backend %p: the old swapchain is gone\n", (void *)self);
    // the swapchain of an xcb surface takes the window's size: the old swapchain is gone before the window changes
    if (_x11Child && _size.width > 0 && _size.height > 0)
      _windowServerX11ResizeChild(_x11Child, (int)_size.width, (int)_size.height);
    if (_device && glBackend()) {
      auto device=((MTLDeviceInternal *)_device).device;
      if (_window) _kit=PDMakeGLFWLayer(device,_window);
      else if (_framePresenter) _kit=PDMakeFrameLayer(device,_framePresenter,presentAppKitFrame,
        acquireAppKitFrame,commitAppKitFrame,cancelAppKitFrame,(size_t)_size.width,(size_t)_size.height);
    } else if (_device && _surface) {
      _kit = IndiumKit::Layer::make(_surface, ((MTLDeviceInternal *)_device).device, (size_t)_size.width,
                                    (size_t)_size.height);
      _kitFailed = !_kit;
      if (trace)
        fprintf(stderr, "CAMetalLayer backend %p: new swapchain %p at %gx%g\n", (void *)self, (void *)_kit.get(), _size.width, _size.height);
    }
    if (_kit && format != MTLPixelFormatBGRA8Unorm)
      _kit->setPixelFormat((Indium::PixelFormat)format);
  } else if (format != (NSUInteger)_pixelFormat && _kit) {
    _kit->setPixelFormat((Indium::PixelFormat)format);
  }
  _pixelFormat = (MTLPixelFormat)format;
}

// whether the layer's window is on screen: a FIFO swapchain needs the compositor to show the surface
- (BOOL)_windowIsShown {
  Class appClass = NSClassFromString(@"NSApplication");
  id app = appClass ? [appClass performSelector:@selector(sharedApplication)] : nil;
  id window = app && _windowNumber > 0 ? [app windowWithWindowNumber:_windowNumber] : nil;

  return window ? [window isVisible] : YES;
}

- (id<CAMetalDrawable>)nextDrawable {
  std::shared_ptr<IndiumKit::Drawable> d;
  static auto setVisible = (void (*)(uint64_t, int))dlsym(RTLD_DEFAULT, "pdmtl_surface_set_visible");

  if (setVisible && _surface != VK_NULL_HANDLE)
    setVisible((uint64_t)_surface, [self _windowIsShown]);
  if (!_kit && !_kitFailed && _device)
    [self configureDevice:_device pixelFormat:_pixelFormat size:_size];
  if (!_kit || !(d = _kit->nextDrawable())) {
    static int logged;
    if (!logged++)
      fprintf(stderr, "CAMetalLayer: no drawable (device %p, surface %d, swapchain %d, size %gx%g)\n", (void *)_device,
              _surface != VK_NULL_HANDLE, _kit != nullptr, _size.width, _size.height);
    return nil;
  }
  return [[[CAMetalDrawableInternal alloc] initWithKitDrawable:d layer:_layer] autorelease];
}

@end

void *PDMetalLayerCreateForGLFWWindow(void *window) {
  return [[CAMetalLayer alloc] initWithGLFWWindow:window];
}

static double now(void) {
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec * 1e-9;
}

@implementation MTKView {
  MTLPixelFormat _colorPixelFormat;
  GLFWwindow *_glfw;
  CAMetalLayer *_layer;
  id<MTLDevice> _device;
  id<CAMetalDrawable> _drawable;
  MTLRenderPassDescriptor *_pass;
  NSTimer *_timer;
  CGSize _size;
  id<MTLTexture> _depthTexture, _msaaTexture;
}

@synthesize delegate = _delegate, clearColor = _clearColor;
@synthesize preferredFramesPerSecond = _preferredFramesPerSecond, paused = _paused;
@synthesize enableSetNeedsDisplay = _enableSetNeedsDisplay, framebufferOnly = _framebufferOnly;
@synthesize layer = _layer, title = _title;
@synthesize depthStencilPixelFormat = _depthStencilPixelFormat, clearDepth = _clearDepth, clearStencil = _clearStencil;
@synthesize depthStencilAttachmentTextureUsage = _depthStencilAttachmentTextureUsage;
@synthesize depthStencilStorageMode = _depthStencilStorageMode, sampleCount = _sampleCount;
@synthesize multisampleColorAttachmentTextureUsage = _multisampleColorAttachmentTextureUsage;

- (void)setDefaults {
  _colorPixelFormat = MTLPixelFormatBGRA8Unorm, _clearColor = MTLClearColorMake(0, 0, 0, 1);
  _preferredFramesPerSecond = 60, _framebufferOnly = YES, _clearDepth = 1;
  _sampleCount = 1, _depthStencilAttachmentTextureUsage = MTLTextureUsageRenderTarget;
  _depthStencilStorageMode = MTLStorageModePrivate, _multisampleColorAttachmentTextureUsage = MTLTextureUsageRenderTarget;
}

- (instancetype)initWithFrame:(CGRect)frame device:(id<MTLDevice>)device {
  if (!(self = [super initWithFrame:frame]))
    return nil;
  [self setDefaults];
  _size = frame.size;
  self.device = device;
  return self;
}

// from a nib (a compiled storyboard's view): no device until one is set
- (instancetype)initWithCoder:(NSCoder *)coder {
  if (!(self = [super initWithCoder:coder]))
    return nil;
  [self setDefaults];
  _size = [self frame].size;
  return self;
}

// the NSView initializer, as a storyboard or nib makes the view: no device until one is set
- (instancetype)initWithFrame:(NSRect)frame {
  return [self initWithFrame:frame device:nil];
}

- (MTLPixelFormat)colorPixelFormat {
  return _colorPixelFormat;
}

- (void)setColorPixelFormat:(MTLPixelFormat)format {
  _colorPixelFormat = format;
  _layer.pixelFormat = format;
}

- (void)dealloc {
  [_timer invalidate];
  [self releaseDrawables];
  [_layer release];
  [_device release];
  [_title release];
  [_depthTexture release];
  [_msaaTexture release];
  if (_glfw)
    glfwDestroyWindow(_glfw);
  [super dealloc];
}

- (id<MTLDevice>)device {
  return _device;
}

- (void)setDevice:(id<MTLDevice>)device {
  [device retain];
  [_device release];
  _device = device;
  _layer.device = device;
}

- (void)setTitle:(NSString *)title {
  [_title release];
  _title = [title copy];
  if (_glfw)
    glfwSetWindowTitle(_glfw, [_title UTF8String]);
}

- (CGSize)drawableSize {
  return _layer ? _layer.drawableSize : _size;
}

- (void)setDrawableSize:(CGSize)size {
  _size = size;
  _layer.drawableSize = size;
}

// AppKit: the view's rectangle in Wayland terms, from the window's top left
- (CGRect)rectInWindow {
  NSRect r = [self convertRect:[self bounds] toView:nil];
  CGRect out;

  out.origin.x = r.origin.x;
  out.origin.y = [[self window] frame].size.height - (r.origin.y + r.size.height);
  out.size = r.size;
  return out;
}

- (void)viewDidMoveToWindow {
  [super viewDidMoveToWindow];
  [_timer invalidate];
  _timer = nil;
  [self releaseDrawables];
  if (_glfw)
    return;
  [_layer release];
  _layer = nil;
  if (![self window])
    return;

  CGRect r = [self rectInWindow];
  if (!(_layer = [[CAMetalLayer alloc] initWithWindowNumber:[[self window] windowNumber] origin:r.origin size:r.size]))
    return;
  _size = r.size;
  _layer.pixelFormat = _colorPixelFormat;
  _layer.device = _device;
  _timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / (_preferredFramesPerSecond > 0 ? _preferredFramesPerSecond : 60)
                                            target:self
                                          selector:@selector(_drawFromTimer:)
                                          userInfo:nil
                                           repeats:YES];
}

- (void)_drawFromTimer:(NSTimer *)timer {
  (void)timer;
  if (!_paused && !_enableSetNeedsDisplay)
    [self draw];
}

// AppKit: the subsurface follows the view, and the delegate hears about a new size
- (void)setFrameSize:(NSSize)size {
  [super setFrameSize:size];
  if (_layer && !_glfw && [self window]) {
    CGRect r = [self rectInWindow];

    [_layer setWindowOrigin:r.origin];
    if (r.size.width != _layer.drawableSize.width || r.size.height != _layer.drawableSize.height) {
      [self releaseDrawables];
      _layer.drawableSize = r.size;
      [_delegate mtkView:self drawableSizeWillChange:r.size];
    }
  }
}

- (void)setFrameOrigin:(NSPoint)origin {
  [super setFrameOrigin:origin];
  if (_layer && !_glfw && [self window])
    [_layer setWindowOrigin:[self rectInWindow].origin];
}

- (void)drawRect:(NSRect)rect {
  (void)rect;
  if (_enableSetNeedsDisplay && _layer)
    [self draw];
}

- (id<CAMetalDrawable>)currentDrawable {
  if (!_drawable)
    _drawable = [[_layer nextDrawable] retain];
  return _drawable;
}

- (MTLRenderPassDescriptor *)currentRenderPassDescriptor {
  id<CAMetalDrawable> d;

  if (_pass)
    return _pass;
  if (!(d = self.currentDrawable))
    return nil;
  _pass = [[MTLRenderPassDescriptor alloc] init];
  _pass.colorAttachments[0].texture = d.texture;
  _pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  _pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  _pass.colorAttachments[0].clearColor = _clearColor;
  if (_sampleCount > 1 && self.multisampleColorTexture) {
    _pass.colorAttachments[0].texture = _msaaTexture;
    _pass.colorAttachments[0].resolveTexture = d.texture;
    _pass.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
  }
  if (_depthStencilPixelFormat != MTLPixelFormatInvalid && self.depthStencilTexture) {
    _pass.depthAttachment.texture = _depthTexture;
    _pass.depthAttachment.loadAction = MTLLoadActionClear;
    _pass.depthAttachment.storeAction = MTLStoreActionDontCare;
    _pass.depthAttachment.clearDepth = _clearDepth;
    if (_depthStencilPixelFormat == MTLPixelFormatDepth32Float_Stencil8 || _depthStencilPixelFormat == MTLPixelFormatStencil8) {
      _pass.stencilAttachment.texture = _depthTexture;
      _pass.stencilAttachment.loadAction = MTLLoadActionClear;
      _pass.stencilAttachment.storeAction = MTLStoreActionDontCare;
      _pass.stencilAttachment.clearStencil = _clearStencil;
    }
  }
  return _pass;
}

// made again whenever the drawable changes size
- (id<MTLTexture>)depthStencilTexture {
  id<MTLTexture> color = self.currentDrawable.texture;
  MTLTextureDescriptor *desc;

  if (_depthStencilPixelFormat == MTLPixelFormatInvalid || !color)
    return nil;
  if (_depthTexture && _depthTexture.width == color.width && _depthTexture.height == color.height &&
      _depthTexture.pixelFormat == _depthStencilPixelFormat && _depthTexture.sampleCount == MAX(_sampleCount, 1u))
    return _depthTexture;
  [_depthTexture release];
  desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_depthStencilPixelFormat
                                                            width:color.width
                                                           height:color.height
                                                        mipmapped:NO];
  desc.usage = _depthStencilAttachmentTextureUsage, desc.storageMode = _depthStencilStorageMode;
  if (_sampleCount > 1)
    desc.textureType = MTLTextureType2DMultisample, desc.sampleCount = _sampleCount;
  _depthTexture = [_device newTextureWithDescriptor:desc];
  return _depthTexture;
}

// the drawable's size and format at sampleCount samples, made again when any of them changes
- (id<MTLTexture>)multisampleColorTexture {
  id<MTLTexture> color = self.currentDrawable.texture;
  MTLTextureDescriptor *desc;

  if (_sampleCount <= 1 || !color)
    return nil;
  if (_msaaTexture && _msaaTexture.width == color.width && _msaaTexture.height == color.height &&
      _msaaTexture.pixelFormat == color.pixelFormat && _msaaTexture.sampleCount == _sampleCount)
    return _msaaTexture;
  [_msaaTexture release];
  desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:color.pixelFormat width:color.width
                                                           height:color.height mipmapped:NO];
  desc.textureType = MTLTextureType2DMultisample, desc.sampleCount = _sampleCount;
  desc.usage = _multisampleColorAttachmentTextureUsage, desc.storageMode = MTLStorageModePrivate;
  _msaaTexture = [_device newTextureWithDescriptor:desc];
  return _msaaTexture;
}

- (void)releaseDrawables {
  [_pass release];
  [_drawable release];
  _pass = nil, _drawable = nil;
}

- (void)draw {
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

  [_delegate drawInMTKView:self];
  [self releaseDrawables];
  [pool release];
}

- (void)run {
  const char *fps = getenv("PD_MTK_FPS"), *limit = getenv("PD_MTK_FRAMES");
  long frames = 0, max = limit ? atol(limit) : 0;
  double t0 = now();
  long n0 = 0;

  if (!_glfw) {
    if (!glfwInit()) {
      fprintf(stderr, "MTKView: GLFW could not open the display\n");
      return;
    }
    glfwWindowHint(GLFW_CLIENT_API, glBackend()?GLFW_OPENGL_API:GLFW_NO_API);
    if (glBackend()) {
      glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3); glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,2);
      glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    }
    _glfw = glfwCreateWindow((int)_size.width, (int)_size.height, _title ? [_title UTF8String] : "Metal", NULL, NULL);
    [_layer release];
    if (!_glfw || !(_layer = [[CAMetalLayer alloc] initWithGLFWWindow:_glfw]))
      return;
    _layer.pixelFormat = _colorPixelFormat;
    _layer.device = _device;
  }

  while (!glfwWindowShouldClose(_glfw) && (!max || frames < max)) {
    glfwPollEvents();
    if (_paused) {
      glfwWaitEventsTimeout(0.1);
      continue;
    }
    // a tiling compositor or the user resized the window: the delegate hears it before the next frame
    {
      int w, h;

      glfwGetFramebufferSize(_glfw, &w, &h);
      if (w > 0 && h > 0 && (w != (int)_layer.drawableSize.width || h != (int)_layer.drawableSize.height)) {
        CGSize size;

        size.width = w, size.height = h;
        _layer.drawableSize = size;
        [_delegate mtkView:self drawableSizeWillChange:size];
      }
    }
    [self draw];
    frames++;
    if (fps && now() - t0 >= 1) {
      printf("MTKView: %.1f fps\n", (frames - n0) / (now() - t0));
      fflush(stdout);
      t0 = now(), n0 = frames;
    }
  }
}

@end
