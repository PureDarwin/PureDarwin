// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#define GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include "pdmtl_window.h"
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include "opengl/gl.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

#include "vulkan/vk.h"

#define VK_FUNCS(X)                                                                                                   \
  X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                              \
  X(vkGetPhysicalDeviceSurfaceFormatsKHR) X(vkGetPhysicalDeviceSurfacePresentModesKHR)                              \
  X(vkGetPhysicalDeviceMemoryProperties) X(vkGetDeviceProcAddr)                                                      \
  X(vkDestroySurfaceKHR)

#define VK_DEV_FUNCS(X)                                                                                               \
  X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR)               \
  X(vkQueuePresentKHR) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateFence) X(vkWaitForFences)                \
  X(vkResetFences) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)  \
  X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkResetCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage)       \
  X(vkCmdClearColorImage) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory)  \
  X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkDeviceWaitIdle) X(vkCreateSemaphore) \
  X(vkDestroySemaphore) X(vkDestroyFence) X(vkDestroyCommandPool)

#define DECL(f) static PFN_##f f;
VK_FUNCS(DECL)
VK_DEV_FUNCS(DECL)

#define MAX_IMAGES 8
#define MAX_EVENTS 64

struct pdmtl_window {
  int acquire_stalled; // the last wait for a free image ran out of time
  int hidden;          // the layer's window is not shown: its presents are not paced
  uint64_t last_present_us;
  struct pdmtl_window *next_surface_window;
  // null for a surface someone else made (pdmtl_surface_attach): its size is req_w x req_h
  GLFWwindow *glfw;
  int gl, own_glfw;
  void *frame_context;
  pdmtl_frame_present frame_present;
  pdmtl_frame_acquire frame_acquire;
  pdmtl_frame_commit frame_commit;
  pdmtl_frame_cancel frame_cancel;
  int zero, own_surface, req_w, req_h, srgb;
  VkInstance inst;
  VkPhysicalDevice phys;
  VkDevice dev;
  VkQueue queue;
  uint32_t qfam;
  VkSurfaceKHR surface;
  VkSwapchainKHR swap;
  VkImage images[MAX_IMAGES];
  VkImageView views[MAX_IMAGES];
  uint32_t nimages, w, h;
  int stale, swapchain_failed;
  uint64_t swapchain_retry_us;
  VkFence fence;
  // a slot per swapchain image, so two frames can be in flight: the app acquires the next image while the
  // device thread still draws and presents the last one. Each has its own pool, its command buffers are
  // recorded on either thread
  struct slot {
    struct pdmtl_drawable d;
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkFence fence;
    int busy;
  } slots[MAX_IMAGES];
  // the semaphore a present waits on, one per image
  VkSemaphore rendered[MAX_IMAGES];
  // empties the device's queue before the swapchain is rebuilt under frames in flight
  void (*drain)(void *);
  void *drain_ctx;
  VkBuffer staging;
  VkDeviceMemory staging_mem;
  void *staging_map;
  uint32_t swapchain_storage, swapchain_capacity;
  struct pdmtl_drawable drawable;
  size_t drawable_capacity;
  struct pdmtl_event ev[MAX_EVENTS];
  unsigned ev_head, ev_tail;
};

static void push(struct pdmtl_window *w, struct pdmtl_event e) {
  unsigned next = (w->ev_tail + 1) % MAX_EVENTS;

  // a full queue drops the newest event
  if (next == w->ev_head)
    return;
  w->ev[w->ev_tail] = e;
  w->ev_tail = next;
}

static void on_key(GLFWwindow *g, int key, int scancode, int action, int mods) {
  (void)scancode, (void)mods;
  push(glfwGetWindowUserPointer(g), (struct pdmtl_event){ .type = PDMTL_EV_KEY, .key = key, .action = action });
}

static void on_move(GLFWwindow *g, double x, double y) {
  push(glfwGetWindowUserPointer(g), (struct pdmtl_event){ .type = PDMTL_EV_MOUSE_MOVE, .x = x, .y = y });
}

static void on_button(GLFWwindow *g, int button, int action, int mods) {
  double x, y;

  (void)mods;
  glfwGetCursorPos(g, &x, &y);
  push(glfwGetWindowUserPointer(g),
       (struct pdmtl_event){ .type = PDMTL_EV_MOUSE_BUTTON, .button = button, .action = action, .x = x, .y = y });
}

static void on_resize(GLFWwindow *g, int w, int h) {
  struct pdmtl_window *win = glfwGetWindowUserPointer(g);

  win->stale = 1;
  win->swapchain_failed = 0;
  push(win, (struct pdmtl_event){ .type = PDMTL_EV_RESIZE, .w = w, .h = h });
}

static void on_close(GLFWwindow *g) {
  push(glfwGetWindowUserPointer(g), (struct pdmtl_event){ .type = PDMTL_EV_CLOSE });
}

static uint32_t mem_type(struct pdmtl_window *w, uint32_t bits, VkMemoryPropertyFlags want) {
  VkPhysicalDeviceMemoryProperties mp;

  vkGetPhysicalDeviceMemoryProperties(w->phys, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
    if ((bits & 1u << i) && (mp.memoryTypes[i].propertyFlags & want) == want)
      return i;
  }
  return UINT32_MAX;
}

static void barrier(VkCommandBuffer cb, VkImage im, VkImageLayout from, VkImageLayout to) {
  VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };

  b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  b.oldLayout = from, b.newLayout = to, b.image = im;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, b.subresourceRange.levelCount = 1;
  b.subresourceRange.layerCount = 1;
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 1, &b);
}

// the slots' command buffers share one pool with no lock of its own, and the main thread (next drawable) and the
// device thread (clear, present) both record: the queue lock is held from here until submit_signal
static void begin(struct pdmtl_window *w, struct slot *s) {
  VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };

  pd_vk_lock();
  if (s->busy) {
    vkWaitForFences(w->dev, 1, &s->fence, 1, UINT64_MAX);
    vkResetFences(w->dev, 1, &s->fence);
    s->busy = 0;
  }
  vkResetCommandBuffer(s->cb, 0);
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(s->cb, &bi);
}

// on the executor's queue: its barriers order these after everything the executor submitted before. Nothing
// waits here, signal sets the semaphore a present waits on
static void submit_signal(struct pdmtl_window *w, struct slot *s, int signal) {
  VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };

  vkEndCommandBuffer(s->cb);
  si.commandBufferCount = 1, si.pCommandBuffers = &s->cb;
  // one semaphore per swapchain image: a present may still hold the last image's
  if (signal)
    si.signalSemaphoreCount = 1, si.pSignalSemaphores = &w->rendered[s->d.index];
  vkQueueSubmit(w->queue, 1, &si, s->fence);
  s->busy = 1;
  pd_vk_unlock();
}

static void submit(struct pdmtl_window *w, struct slot *s) {
  submit_signal(w, s, 0);
}

// a swapchain the window has replaced: its destruction can wait on the window system's present events for as long as
// they do not come (an X server that stopped sending them after a resize), so a thread of its own waits, not the
// caller that wants the new one. The new swapchain was made with this one as its oldSwapchain, which is what lets
// two exist on a window
struct retired {
  VkDevice dev;
  VkSwapchainKHR swapchain;
};

static void *retire_thread(void *arg) {
  struct retired *r = arg;

  vkDestroySwapchainKHR(r->dev, r->swapchain, 0);
  free(r);
  return 0;
}

static void retire_swapchain(VkDevice dev, VkSwapchainKHR swapchain) {
  struct retired *r;
  pthread_t t;

  if (!swapchain)
    return;
  if ((r = malloc(sizeof(*r)))) {
    r->dev = dev, r->swapchain = swapchain;
    if (!pthread_create(&t, 0, retire_thread, r)) {
      pthread_detach(t);
      return;
    }
    free(r);
  }
  vkDestroySwapchainKHR(dev, swapchain, 0);
}

// the views and staging buffer of the swapchain go, the swapchain itself is handed back for the next one's oldSwapchain
static VkSwapchainKHR release_swapchain(struct pdmtl_window *w) {
  VkSwapchainKHR old = w->swap;

  if (!old)
    return 0;
  vkDeviceWaitIdle(w->dev);
  for (uint32_t i = 0; i < w->nimages; i++) {
    if (w->slots[i].d.texture.off)
      pd_vk_external_attachment(w->slots[i].d.texture.off, 0, 0);
    w->slots[i].d.texture.off = 0;
    if (w->views[i])
      vkDestroyImageView(w->dev, w->views[i], 0);
    w->views[i] = 0;
  }
  if (w->staging) {
    if (w->staging_map)
      vkUnmapMemory(w->dev, w->staging_mem);
    vkDestroyBuffer(w->dev, w->staging, 0);
    if (w->staging_mem)
      vkFreeMemory(w->dev, w->staging_mem, 0);
  }
  w->swap = 0, w->staging = 0, w->staging_mem = 0, w->staging_map = NULL, w->nimages = 0;
  return old;
}

static void destroy_swapchain(struct pdmtl_window *w) {
  VkSwapchainKHR swapchain = release_swapchain(w);
  if (swapchain)
    vkDestroySwapchainKHR(w->dev, swapchain, NULL);
}

static int make_swapchain(struct pdmtl_window *w) {
  VkSurfaceCapabilitiesKHR caps;
  VkSwapchainCreateInfoKHR ci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
  VkSurfaceFormatKHR fmts[64];
  VkFormat vkfmt;
  VkPresentModeKHR modes[16], present = VK_PRESENT_MODE_FIFO_KHR;
  VkResult r;
  uint32_t nf = 64, nm = 16, i;
  int fw, fh;

  VkSwapchainKHR old, swap;

  if (w->swap && w->drain)
    w->drain(w->drain_ctx);
  old = release_swapchain(w);
  fw = w->req_w, fh = w->req_h;
  if (w->glfw)
    glfwGetFramebufferSize(w->glfw, &fw, &fh);
  if (fw <= 0 || fh <= 0) {
    static unsigned told;

    if (told++ < 8)
      fprintf(stderr, "pdmtl: no swapchain for a %dx%d window\n", fw, fh);
    retire_swapchain(w->dev, old);
    return -1;
  }
  r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(w->phys, w->surface, &caps);
  if (r != VK_SUCCESS) {
    fprintf(stderr, "pdmtl: cannot get surface capabilities (VkResult %d)\n", (int)r);
    retire_swapchain(w->dev, old);
    return -1;
  }
  r = vkGetPhysicalDeviceSurfaceFormatsKHR(w->phys, w->surface, &nf, fmts);
  if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
    fprintf(stderr, "pdmtl: cannot get surface formats (VkResult %d)\n", (int)r);
    retire_swapchain(w->dev, old);
    return -1;
  }
  // Presents are paced here (pace_present), not by FIFO: a FIFO swapchain waits for the compositor's frame callbacks, which a
  // window that is not shown (the splash window of a Java application, shown and then hidden) never sends, and what renders into
  // it stalls for good. PDMTL_PRESENT_MODE=fifo asks for the swapchain's own vsync again
  if ((!getenv("PDMTL_PRESENT_MODE") || strcmp(getenv("PDMTL_PRESENT_MODE"), "fifo") != 0) &&
      vkGetPhysicalDeviceSurfacePresentModesKHR(w->phys, w->surface, &nm, modes) == VK_SUCCESS) {
    for (i = 0; i < nm; i++)
      if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR)
        present = VK_PRESENT_MODE_MAILBOX_KHR;
  }
  vkfmt = w->srgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
  for (i = 0; i < nf && fmts[i].format != vkfmt; i++) {
  }
  if (i == nf && w->srgb) {
    fprintf(stderr, "pdmtl: the surface has no B8G8R8A8_SRGB format, presenting BGRA8Unorm\n");
    w->srgb = 0, vkfmt = VK_FORMAT_B8G8R8A8_UNORM;
    for (i = 0; i < nf && fmts[i].format != vkfmt; i++) {
    }
  }
  if (i == nf) {
    fprintf(stderr, "pdmtl: the surface has no B8G8R8A8_UNORM format\n");
    retire_swapchain(w->dev, old);
    return -1;
  }

  w->w = caps.currentExtent.width != 0xffffffffu ? caps.currentExtent.width : (uint32_t)fw;
  w->h = caps.currentExtent.height != 0xffffffffu ? caps.currentExtent.height : (uint32_t)fh;
  ci.surface = w->surface;
  ci.minImageCount = caps.minImageCount + 1 > MAX_IMAGES ? MAX_IMAGES : caps.minImageCount + 1;
  if (caps.maxImageCount && ci.minImageCount > caps.maxImageCount)
    ci.minImageCount = caps.maxImageCount;
  ci.imageFormat = vkfmt, ci.imageColorSpace = fmts[i].colorSpace;
  ci.imageExtent.width = w->w, ci.imageExtent.height = w->h, ci.imageArrayLayers = 1;
  ci.imageUsage = (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                   VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) & caps.supportedUsageFlags;
  ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE, ci.preTransform = caps.currentTransform;
  ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, ci.presentMode = present, ci.clipped = 1;
  ci.oldSwapchain = old;
  r = vkCreateSwapchainKHR(w->dev, &ci, 0, &swap);
  retire_swapchain(w->dev, old);
  if (r != VK_SUCCESS) {
    fprintf(stderr, "pdmtl: no swapchain at %ux%u, vkCreateSwapchainKHR %d\n", w->w, w->h, (int)r);
    return -1;
  }
  w->swap = swap;
  w->nimages = MAX_IMAGES;
  r = vkGetSwapchainImagesKHR(w->dev, w->swap, &w->nimages, w->images);
  if (r != VK_SUCCESS) {
    fprintf(stderr, "pdmtl: cannot get swapchain images (VkResult %d)\n", (int)r);
    w->nimages = 0;
    destroy_swapchain(w);
    return -1;
  }
  for (i = 0; i < w->nimages; i++) {
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };

    vi.image = w->images[i], vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = vkfmt;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    VkImageView view;
    r = vkCreateImageView(w->dev, &vi, NULL, &view);
    if (r != VK_SUCCESS) {
      fprintf(stderr, "pdmtl: cannot create swapchain image view (VkResult %d)\n", (int)r);
      destroy_swapchain(w);
      return -1;
    }
    w->views[i] = view;
  }

  // Keep one allocation for the swapchain's CPU fallback images. The previous
  // swapchain has drained, so discard cached state before changing the layout.
  {
    uint64_t pitch = (uint64_t)w->w * 4;
    uint64_t stride = pitch <= UINT32_MAX && w->h && pitch <= UINT32_MAX / w->h
        ? (pitch * w->h + 255) & ~(uint64_t)255 : 0;

    if (!stride || !w->nimages || stride > UINT32_MAX / w->nimages) {
      fprintf(stderr, "pdmtl: no swapchain storage for %u %ux%u images\n", w->nimages, w->w, w->h);
      retire_swapchain(w->dev, release_swapchain(w));
      return -1;
    }
    uint32_t bytes = (uint32_t)(stride * w->nimages);
    if (bytes > w->swapchain_capacity) {
      // the old images' block goes back first: the new one may be it again
      pdmtl_release(w->swapchain_storage, w->swapchain_capacity);
      w->swapchain_storage = 0, w->swapchain_capacity = 0;
      uint32_t off = pdmtl_try_alloc(bytes);
      if (!off) {
        static unsigned told;

        if (told++ < 8)
          fprintf(stderr, "pdmtl: no swapchain: the arena has no %u bytes for %u %ux%u images\n", bytes, w->nimages, w->w, w->h);
        retire_swapchain(w->dev, release_swapchain(w));
        return -1;
      }
      w->swapchain_storage = off;
      w->swapchain_capacity = bytes;
    } else {
      pdmtl_dirty(w->swapchain_storage, w->swapchain_capacity);
    }
    for (i = 0; i < w->nimages; i++) {
      struct pdmtl_drawable *d = &w->slots[i].d;

      d->texture.w = w->w, d->texture.h = w->h, d->texture.fmt = w->srgb ? 18 : 0;
      d->texture.bpr = w->w * 4;
      d->texture.off = w->swapchain_storage + (uint32_t)(i * stride);
      d->texture.contents = pdmtl_arena() + d->texture.off;
      d->win = w, d->index = i;
    }
  }

  // copy mode presents through it every frame, zero-copy only a frame the CPU finished
  {
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    VkMemoryRequirements rq;

    bi.size = (VkDeviceSize)w->w * w->h * 4, bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    r = vkCreateBuffer(w->dev, &bi, 0, &w->staging);
    if (r == VK_SUCCESS) {
      vkGetBufferMemoryRequirements(w->dev, w->staging, &rq);
      ai.allocationSize = rq.size;
      ai.memoryTypeIndex =
        mem_type(w, rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      r = ai.memoryTypeIndex == UINT32_MAX ? VK_ERROR_FEATURE_NOT_PRESENT
                                         : vkAllocateMemory(w->dev, &ai, 0, &w->staging_mem);
    }
    if (r == VK_SUCCESS)
      r = vkBindBufferMemory(w->dev, w->staging, w->staging_mem, 0);
    if (r == VK_SUCCESS)
      r = vkMapMemory(w->dev, w->staging_mem, 0, VK_WHOLE_SIZE, 0, &w->staging_map);
    if (r != VK_SUCCESS) {
      fprintf(stderr, "pdmtl: no staging buffer at %ux%u (VkResult %d)\n", w->w, w->h, (int)r);
      destroy_swapchain(w);
      return -1;
    }
  }
  w->stale = 0;
  return 0;
}

static int attach(struct pdmtl_window *w);

struct pdmtl_window *pdmtl_frame_attach(void *context, pdmtl_frame_present present, int width, int height) {
  if (!present || width <= 0 || height <= 0) return 0;
  struct pdmtl_window *w = calloc(1,sizeof(*w));
  if (!w) return 0;
  w->gl=1; w->frame_context=context; w->frame_present=present; w->req_w=width; w->req_h=height;
  w->drawable.win=w;
  return w;
}

struct pdmtl_window *pdmtl_frame_attach_buffers(void *context, pdmtl_frame_present present,
    pdmtl_frame_acquire acquire, pdmtl_frame_commit commit, pdmtl_frame_cancel cancel, int width, int height) {
  if (!acquire || !commit || !cancel) return 0;
  struct pdmtl_window *w=pdmtl_frame_attach(context,present,width,height);
  if (w) w->frame_acquire=acquire, w->frame_commit=commit, w->frame_cancel=cancel;
  return w;
}

static int glfw_present_frame(void *context,const void *pixels,int width,int height,int pitch) {
  GLFWwindow *window=context;
  glfwMakeContextCurrent(window);
  // Resolve entry points from the current GLFW context's driver.
#define LOAD_GL(name) \
  __typeof__(&name) current_##name = (__typeof__(&name))glfwGetProcAddress(#name); \
  if (!current_##name) { \
    glfwMakeContextCurrent(0); \
    return -1; \
  }
  LOAD_GL(glBindFramebuffer)
  LOAD_GL(glBindTexture)
  LOAD_GL(glBlitFramebuffer)
  LOAD_GL(glDeleteFramebuffers)
  LOAD_GL(glDeleteTextures)
  LOAD_GL(glDisable)
  LOAD_GL(glFramebufferTexture2D)
  LOAD_GL(glGenFramebuffers)
  LOAD_GL(glGenTextures)
  LOAD_GL(glGetError)
  LOAD_GL(glPixelStorei)
  LOAD_GL(glTexImage2D)
#undef LOAD_GL
  GLuint texture=0,fbo=0;
  current_glGenTextures(1,&texture); current_glBindTexture(GL_TEXTURE_2D,texture);
  current_glPixelStorei(GL_UNPACK_ROW_LENGTH,pitch/4);
  current_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,width,height,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
  current_glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
  current_glGenFramebuffers(1,&fbo); current_glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
  current_glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
  current_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
  int w,h; glfwGetFramebufferSize(window,&w,&h);
  current_glDisable(GL_SCISSOR_TEST);
  current_glBlitFramebuffer(0,0,width,height,0,h,w,0,GL_COLOR_BUFFER_BIT,GL_LINEAR);
  int rc=current_glGetError()==GL_NO_ERROR?0:-1;
  current_glBindFramebuffer(GL_FRAMEBUFFER,0); current_glDeleteFramebuffers(1,&fbo); current_glDeleteTextures(1,&texture);
  if (!rc) glfwSwapBuffers(window);
  glfwMakeContextCurrent(0);
  return rc;
}

struct pdmtl_window *pdmtl_glfw_attach(void *window) {
  int width,height;
  if (!window) return 0;
  glfwGetFramebufferSize(window,&width,&height);
  struct pdmtl_window *w=pdmtl_frame_attach(window,glfw_present_frame,width,height);
  if (w) w->glfw=window;
  return w;
}

struct pdmtl_window *pdmtl_window_create(int width, int height, const char *title) {
  static const char *const dev_ext[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
  struct pdmtl_window *w = calloc(1, sizeof(*w));
  struct pd_vk_handles h;
  const char **iext;
  uint32_t niext;

  if (pd_gl_enabled()) {
    free(w);
    if (!glfwInit()) return 0;
    glfwWindowHint(GLFW_CLIENT_API,GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3); glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,2);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow *window=glfwCreateWindow(width,height,title,0,0);
    if (!window) return 0;
    w=pdmtl_glfw_attach(window);
    if (!w) { glfwDestroyWindow(window); return 0; }
    w->own_glfw=1;
    glfwSetWindowUserPointer(window,w);
    glfwSetKeyCallback(window,on_key); glfwSetCursorPosCallback(window,on_move);
    glfwSetMouseButtonCallback(window,on_button); glfwSetFramebufferSizeCallback(window,on_resize); glfwSetWindowCloseCallback(window,on_close);
    return w;
  }
  if (!glfwInit() || !glfwVulkanSupported()) {
    fprintf(stderr, "pdmtl: GLFW or its Vulkan loader is unavailable\n");
    return 0;
  }
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  if (!(w->glfw = glfwCreateWindow(width, height, title, 0, 0)))
    return 0;
  glfwSetWindowUserPointer(w->glfw, w);
  glfwSetKeyCallback(w->glfw, on_key);
  glfwSetCursorPosCallback(w->glfw, on_move);
  glfwSetMouseButtonCallback(w->glfw, on_button);
  glfwSetFramebufferSizeCallback(w->glfw, on_resize);
  glfwSetWindowCloseCallback(w->glfw, on_close);

  // the executor's device presents too: it has to be created with the surface extensions
  iext = glfwGetRequiredInstanceExtensions(&niext);
  pd_vk_want_extensions(iext, niext, dev_ext, 1);
  if (pd_vk_start(&h)) {
    fprintf(stderr, "pdmtl: no Vulkan device to present with: %s\n", pd_vk_reason());
    return 0;
  }
  if (glfwCreateWindowSurface(h.instance, w->glfw, 0, &w->surface) != VK_SUCCESS)
    return 0;
  w->own_surface = 1; w->own_glfw = 1;
  if (attach(w)) {
    pdmtl_window_destroy(w);
    return NULL;
  }
  return w;
}

// the windows made on a surface the caller owns, so the caller can say whether the surface is shown
static struct pdmtl_window *surface_windows;
static pthread_mutex_t surface_windows_lock = PTHREAD_MUTEX_INITIALIZER;

struct pdmtl_window *pdmtl_surface_attach(uint64_t surface, int width, int height) {
  struct pdmtl_window *w = calloc(1, sizeof(*w));

  if (!w)
    return NULL;
  w->surface = (VkSurfaceKHR)surface, w->req_w = width, w->req_h = height;
  if (attach(w)) {
    pdmtl_window_destroy(w);
    return 0;
  }
  pthread_mutex_lock(&surface_windows_lock);
  w->next_surface_window = surface_windows;
  surface_windows = w;
  pthread_mutex_unlock(&surface_windows_lock);
  return w;
}

// whether the window on the surface is shown: a window that is not shown presents without waiting
void pdmtl_surface_set_visible(uint64_t surface, int visible) {
  pthread_mutex_lock(&surface_windows_lock);
  for (struct pdmtl_window *w = surface_windows; w; w = w->next_surface_window)
    if (w->surface == (VkSurfaceKHR)surface)
      w->hidden = !visible;
  pthread_mutex_unlock(&surface_windows_lock);
}

// the swapchain and everything presenting needs, on the executor's device
static int attach(struct pdmtl_window *w) {
  const char *mode = getenv("PDMTL_PRESENT");
  struct pd_vk_handles h;
  VkBool32 can = 0;
  PFN_vkGetInstanceProcAddr gipa;

  if (pd_vk_start(&h)) {
    fprintf(stderr, "pdmtl: no Vulkan device to present with: %s\n", pd_vk_reason());
    return -1;
  }
  gipa = (PFN_vkGetInstanceProcAddr)h.gipa;
  w->inst = h.instance, w->phys = h.physical, w->dev = h.device, w->queue = h.queue, w->qfam = h.queue_family;
#define LOAD(f) f = (PFN_##f)gipa(w->inst, #f);
  VK_FUNCS(LOAD)
#define LOAD_DEV(f) f = (PFN_##f)vkGetDeviceProcAddr(w->dev, #f);
  VK_DEV_FUNCS(LOAD_DEV)

  vkGetPhysicalDeviceSurfaceSupportKHR(w->phys, w->qfam, w->surface, &can);
  if (!can) {
    fprintf(stderr, "pdmtl: the executor's queue cannot present to this window\n");
    return -1;
  }

  // zero-copy needs the executor to draw: AIRJITD_VULKAN on, and not forced to copy
  w->zero = pd_vk_enabled() && !(mode && !strcmp(mode, "copy"));
  {
    VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };

    pci.queueFamilyIndex = w->qfam, pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateFence(w->dev, &fi, 0, &w->fence) != VK_SUCCESS)
      return -1;
    for (unsigned i = 0; i < MAX_IMAGES; i++) {
      struct slot *s = &w->slots[i];

      if (vkCreateCommandPool(w->dev, &pci, 0, &s->pool) != VK_SUCCESS)
        return -1;
      ai.commandPool = s->pool, ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, ai.commandBufferCount = 1;
      if (vkAllocateCommandBuffers(w->dev, &ai, &s->cb) != VK_SUCCESS ||
          vkCreateFence(w->dev, &fi, 0, &s->fence) != VK_SUCCESS)
        return -1;
    }
    {
      VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
      for (unsigned i = 0; i < MAX_IMAGES; i++) {
        if (vkCreateSemaphore(w->dev, &sci, 0, &w->rendered[i]) != VK_SUCCESS)
          return -1;
      }
    }
  }
  // Caller-owned surfaces create their first swapchain on demand, so a failed
  // allocation can retry on the same window.
  return w->glfw ? make_swapchain(w) : 0;
}

int pdmtl_window_zero_copy(const struct pdmtl_window *w) {
  return w->zero;
}

void pdmtl_window_set_srgb(struct pdmtl_window *w, int srgb) {
  if (!!srgb == w->srgb)
    return;
  w->srgb = !!srgb, w->stale = 1;
  w->swapchain_failed = 0;
}

static uint64_t monotonic_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

struct pdmtl_drawable *pdmtl_next_drawable(struct pdmtl_window *w) {
  VkResult r;
  if (w->gl) {
    if (w->glfw) {
      if (glfwWindowShouldClose(w->glfw)) return 0;
      glfwGetFramebufferSize(w->glfw,&w->req_w,&w->req_h);
    }
    if (w->req_w <= 0 || w->req_h <= 0) return 0;
    if (!w->drawable.texture.contents || w->w != (unsigned)w->req_w || w->h != (unsigned)w->req_h) {
      size_t bytes = (size_t)w->req_w * w->req_h * 4;
      if (bytes > w->drawable_capacity) {
        struct pdmtl_tex texture = pdmtl_new_texture(w->req_w, w->req_h, w->srgb ? 18 : 0);
        if (!texture.contents)
          return 0;
        w->drawable.texture = texture;
        w->drawable_capacity = bytes;
      } else {
        pdmtl_dirty(w->drawable.texture.off, (uint32_t)w->drawable_capacity);
        w->drawable.texture.w = w->req_w;
        w->drawable.texture.h = w->req_h;
        w->drawable.texture.bpr = (uint32_t)w->req_w * 4;
      }
      w->w=w->req_w; w->h=w->req_h;
    }
    w->drawable.texture.fmt=w->srgb?18:0;
    return &w->drawable;
  }

  for (int tries = 0; tries < 4; tries++) {
    if (w->glfw && glfwWindowShouldClose(w->glfw))
      return 0;
    if (w->stale || !w->swap) {
      if (w->swapchain_failed &&
          (w->glfw || monotonic_us() < w->swapchain_retry_us))
        return NULL;
      if (make_swapchain(w)) {
        w->swapchain_failed = 1;
        if (!w->glfw)
          w->swapchain_retry_us = monotonic_us() + 500000;
        return NULL;
      }
      w->swapchain_failed = 0;
    }
    uint32_t index;
    struct slot *s;

    // the swapchain is the device thread's too (its presents): acquire under the queue lock, never blocking in it.
    // A window the compositor does not show (an unmapped surface gets no frame callbacks, so a FIFO swapchain gets no image back)
    // never has an image free: as CAMetalLayer's nextDrawable does after about a second, this gives up and the layer has no
    // drawable, and a layer that gave up before only waits a moment, until an image comes again
    {
      struct timespec t0, t1;
      long limit_ms = w->acquire_stalled ? 10 : 1000;

      clock_gettime(CLOCK_MONOTONIC, &t0);
      for (;;) {
        pd_vk_lock();
        r = vkAcquireNextImageKHR(w->dev, w->swap, 0, VK_NULL_HANDLE, w->fence, &index);
        pd_vk_unlock();
        if (r != VK_NOT_READY && r != VK_TIMEOUT)
          break;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if ((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 >= limit_ms) {
          if (!w->acquire_stalled && getenv("PDMTL_TRACE"))
            fprintf(stderr, "pdmtl: no image came free in %ld ms, the window is not shown, no drawable\n", limit_ms);
          w->acquire_stalled = 1;
          return 0;
        }
        usleep(500);
      }
      w->acquire_stalled = 0;
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
      static unsigned reported;

      if (reported++ < 8)
        fprintf(stderr, "pdmtl: the swapchain is out of date at %ux%u, remaking it\n", w->w, w->h);
      w->stale = 1;
      continue;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
      fprintf(stderr, "pdmtl: no drawable, vkAcquireNextImageKHR %d\n", (int)r);
      return 0;
    }
    if (vkWaitForFences(w->dev, 1, &w->fence, 1, 1000000000ull) != VK_SUCCESS) {
      // the image is lost with the swapchain, which is remade; a new fence replaces the pending one
      w->acquire_stalled = 1;
      w->stale = 1;
      {
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };

        if (vkCreateFence(w->dev, &fi, 0, &w->fence) != VK_SUCCESS)
          w->fence = VK_NULL_HANDLE;
      }
      return 0;
    }
    vkResetFences(w->dev, 1, &w->fence);
    s = &w->slots[index];
    if (w->zero) {
      // GENERAL is the layout the executor's render passes expect, contents start undefined like Metal's
      begin(w, s);
      barrier(s->cb, w->images[index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
      submit(w, s);
      pd_vk_external_attachment(s->d.texture.off, (uint64_t)w->images[index], (uint64_t)w->views[index]);
    }
    return &s->d;
  }
  fprintf(stderr, "pdmtl: no drawable, no swapchain for %dx%d\n", w->req_w, w->req_h);
  return 0;
}

void pdmtl_clear(struct pdmtl_drawable *d, float r, float g, float b, float a) {
  struct pdmtl_window *w = d->win;

  if (w->gl) {
    struct PDDrawTex t={.off=d->texture.off,.w=d->texture.w,.h=d->texture.h,.bpr=d->texture.bpr,.fmt=d->texture.fmt};
    float color[4]={r,g,b,a}; pdmtl_fill(&t,color); return;
  }
  if (w->zero) {
    VkClearColorValue c = { { r, g, b, a } };
    VkImageSubresourceRange sr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    struct slot *s = &w->slots[d->index];

    begin(w, s);
    vkCmdClearColorImage(s->cb, w->images[d->index], VK_IMAGE_LAYOUT_GENERAL, &c, 1, &sr);
    submit(w, s);
  } else {
    uint8_t px[4] = { (uint8_t)(b * 255 + 0.5f), (uint8_t)(g * 255 + 0.5f), (uint8_t)(r * 255 + 0.5f),
                      (uint8_t)(a * 255 + 0.5f) };
    uint32_t v, *p = d->texture.contents;

    memcpy(&v, px, 4);
    for (size_t i = 0; i < (size_t)d->texture.w * d->texture.h; i++) {
      p[i] = v;
    }
  }
}

// a window that is shown gets a present every 60th of a second at most, as vsync would give: the frame's remaining time is slept.
// PDMTL_PACE=0 turns it off, for measuring
static void pace_present(struct pdmtl_window *w) {
  static int off = -1;
  uint64_t now = monotonic_us(), next;

  if (off < 0)
    off = getenv("PDMTL_PACE") && !strcmp(getenv("PDMTL_PACE"), "0");
  if (off || w->hidden)
    return;
  next = w->last_present_us + 16667;
  if (now < next) {
    usleep((useconds_t)(next - now));
    now = next;
  }
  w->last_present_us = now;
}

int pdmtl_present(struct pdmtl_drawable *d) {
  struct pdmtl_window *w = d->win;

  pace_present(w);
  VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
  VkImage im = w->images[d->index];
  struct slot *s = &w->slots[d->index];
  VkResult r;

  if (w->gl) {
    if (w->frame_acquire && w->frame_commit && w->frame_cancel) {
      const char *async=getenv("AIRJITD_GL_ASYNC_PRESENT");
      if (async && !strcmp(async,"1")) {
        int pitch=0, rc;
        void *pixels=w->frame_acquire(w->frame_context,d->texture.w,d->texture.h,&pitch);
        void *ready=NULL; uint32_t ready_w=0,ready_h=0;
        if (pixels && pitch >= (uint64_t)d->texture.w*4)
          rc=pd_gl_present_copy_async(d->texture.off,pixels,pitch,&ready,&ready_w,&ready_h);
        else
          rc=pd_gl_present_copy_async(d->texture.off,NULL,0,&ready,&ready_w,&ready_h);
        if (ready) {
          int cr=rc<0?-1:w->frame_commit(w->frame_context,ready,ready_w,ready_h);
          if (cr) w->frame_cancel(w->frame_context,ready);
          if (rc>=0 && cr) rc=-1;
        }
        if (rc==2) return 0;
        if (pixels) w->frame_cancel(w->frame_context,pixels);
        if (rc<0) {
          fprintf(stderr,"pdmtl: asynchronous OpenGL readback failed\n");
          return -1;
        }
      }
      static unsigned trace_frames;
      static uint64_t trace_acquire, trace_read, trace_commit;
      const char *trace=getenv("INDIUM_PD_TRACE_PRESENT");
      uint64_t t0=trace?monotonic_us():0;
      int pitch=0;
      void *pixels=w->frame_acquire(w->frame_context,d->texture.w,d->texture.h,&pitch);
      uint64_t t1=trace?monotonic_us():0;
      if (pixels && pitch >= (uint64_t)d->texture.w*4) {
        int direct=pd_gl_present_copy(d->texture.off,pixels,pitch);
        uint64_t t2=trace?monotonic_us():0;
        if (direct==0) {
          int rc=w->frame_commit(w->frame_context,pixels,d->texture.w,d->texture.h);
          uint64_t t3=trace?monotonic_us():0;
          if (rc) w->frame_cancel(w->frame_context,pixels);
          if (trace) {
            trace_acquire+=t1-t0; trace_read+=t2-t1; trace_commit+=t3-t2;
            if (++trace_frames==30) {
              static uint64_t trace_last;
              uint64_t now=monotonic_us();
              fprintf(stderr,"pdmtl: direct present avg acquire %.2f ms, readback %.2f ms, commit %.2f ms, %.1f fps\n",
                      trace_acquire/30000.0,trace_read/30000.0,trace_commit/30000.0,
                      trace_last ? 30e6/(now-trace_last) : 0.0);
              trace_last=now;
              trace_frames=0; trace_acquire=trace_read=trace_commit=0;
            }
          }
          return rc;
        }
        w->frame_cancel(w->frame_context,pixels);
        if (direct<0) {
          fprintf(stderr,"pdmtl: refusing to present a failed OpenGL readback\n");
          return -1;
        }
      } else if (pixels) {
        w->frame_cancel(w->frame_context,pixels);
      }
      if (trace && !trace_frames++) fprintf(stderr,"pdmtl: direct frame-buffer path unavailable; using legacy present\n");
    }
    if (pd_gl_sync(d->texture.off,d->texture.bpr*d->texture.h)) {
      fprintf(stderr,"pdmtl: refusing to present a failed OpenGL readback\n");
      return -1;
    }
    pdmtl_sync(d->texture.off,d->texture.bpr*d->texture.h);
    return w->frame_present(w->frame_context,d->texture.contents,d->texture.w,d->texture.h,d->texture.bpr);
  }
  // the executor's batch goes first, in copy mode the frame's pixels come back from the GPU first
  pd_vk_flush(0);
  if (!w->zero)
    pdmtl_sync(d->texture.off, d->texture.bpr * d->texture.h);
  begin(w, s);
  if (w->zero && !pd_vk_external_written(d->texture.off)) {
    barrier(s->cb, im, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  } else {
    // copy mode, or a frame the CPU finished (a multisample resolve): the arena's pixels go up
    if (w->zero)
      pdmtl_sync(d->texture.off, d->texture.bpr * d->texture.h);
    VkBufferImageCopy cp = { 0 };

    // one staging buffer for every image: the last copy out of it finishes first
    pd_vk_lock();
    vkQueueWaitIdle(w->queue);
    pd_vk_unlock();
    memcpy(w->staging_map, d->texture.contents, (size_t)w->w * w->h * 4);
    barrier(s->cb, im, w->zero ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    cp.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, cp.imageSubresource.layerCount = 1;
    cp.imageExtent.width = w->w, cp.imageExtent.height = w->h, cp.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(s->cb, w->staging, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier(s->cb, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  }
  submit_signal(w, s, 1);
  pd_vk_external_attachment(d->texture.off, 0, 0);

  pi.waitSemaphoreCount = 1, pi.pWaitSemaphores = &w->rendered[d->index];
  pi.swapchainCount = 1, pi.pSwapchains = &w->swap, pi.pImageIndices = &d->index;
  // the queue is the executor's, its submits run on another thread
  pd_vk_lock();
  r = vkQueuePresentKHR(w->queue, &pi);
  pd_vk_unlock();
  if (r != VK_SUCCESS) {
    static unsigned reported;

    if (reported++ < 8)
      fprintf(stderr, "pdmtl: vkQueuePresentKHR %d at %ux%u\n", (int)r, w->w, w->h);
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
    w->stale = 1;
  return r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR || r == VK_ERROR_OUT_OF_DATE_KHR ? 0 : -1;
}

int pdmtl_poll_event(struct pdmtl_window *w, struct pdmtl_event *ev) {
  if (w->ev_head == w->ev_tail && w->glfw)
    glfwPollEvents();
  if (w->ev_head == w->ev_tail)
    return 0;
  *ev = w->ev[w->ev_head];
  w->ev_head = (w->ev_head + 1) % MAX_EVENTS;
  return 1;
}

void pdmtl_window_destroy(struct pdmtl_window *w) {
  if (!w)
    return;
  if (w->gl && w->frame_acquire && w->frame_commit && w->frame_cancel) {
    void *ready=NULL; uint32_t ready_w=0,ready_h=0;
    int rc=pd_gl_present_copy_async(w->drawable.texture.off,NULL,0,&ready,&ready_w,&ready_h);
    if (ready) {
      if (rc<0 || w->frame_commit(w->frame_context,ready,ready_w,ready_h))
        w->frame_cancel(w->frame_context,ready);
    }
  }
  pthread_mutex_lock(&surface_windows_lock);
  for (struct pdmtl_window **pp = &surface_windows; *pp; pp = &(*pp)->next_surface_window)
    if (*pp == w) {
      *pp = w->next_surface_window;
      break;
    }
  pthread_mutex_unlock(&surface_windows_lock);
  if (!w->gl && w->dev) {
    destroy_swapchain(w);
    for (unsigned i = 0; i < MAX_IMAGES; i++) {
      if (w->rendered[i])
        vkDestroySemaphore(w->dev, w->rendered[i], NULL);
      if (w->slots[i].fence)
        vkDestroyFence(w->dev, w->slots[i].fence, NULL);
      if (w->slots[i].pool)
        vkDestroyCommandPool(w->dev, w->slots[i].pool, NULL);
    }
    if (w->fence)
      vkDestroyFence(w->dev, w->fence, NULL);
  }
  // the images' block, for the window that replaces this one (a resize makes a new window on the same surface)
  pdmtl_release(w->swapchain_storage, w->swapchain_capacity);
  if (w->surface && w->own_surface)
    vkDestroySurfaceKHR(w->inst, w->surface, 0);
  if (w->glfw && w->own_glfw) {
    glfwDestroyWindow(w->glfw);
    glfwTerminate();
  }
  free(w);
}

void pdmtl_window_set_drain(struct pdmtl_window *w, void (*drain)(void *), void *ctx) {
  w->drain = drain, w->drain_ctx = ctx;
}
