// vt_hwdec.h - internal interface for native Vulkan Video and VA-API hardware decode backends
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef VT_HWDEC_H
#define VT_HWDEC_H

#include <stdint.h>
#include <stddef.h>
#include "pdvideod_proto.h"

typedef void (*vt_hwdec_frame_cb_t)(void *ctx, int64_t pts,
                                    uint32_t width, uint32_t height,
                                    const uint8_t *y_plane, uint32_t y_stride,
                                    const uint8_t *uv_plane, uint32_t uv_stride);

// VA-API DRM backend (AMD radeon r600_drv_video and amdgpu radeonsi_drv_video)
typedef struct vt_va_session vt_va_session_t;
uint32_t vt_va_supported_codecs(void);
vt_va_session_t *vt_va_create(uint32_t fourcc, uint32_t width, uint32_t height,
                              const uint8_t *extradata_annexb, size_t extradata_len);
int vt_va_decode(vt_va_session_t *s, const uint8_t *annexb, size_t len,
                 int64_t pts, vt_hwdec_frame_cb_t cb, void *cb_ctx);
void vt_va_destroy(vt_va_session_t *s);

// Vulkan Video backend (AMD amdgpu RADV VK_KHR_video_decode_h264)
typedef struct vt_vk_session vt_vk_session_t;
uint32_t vt_vk_supported_codecs(void);
vt_vk_session_t *vt_vk_create(uint32_t fourcc, uint32_t width, uint32_t height,
                              const uint8_t *extradata_annexb, size_t extradata_len);
int vt_vk_decode(vt_vk_session_t *s, const uint8_t *annexb, size_t len,
                 int64_t pts, vt_hwdec_frame_cb_t cb, void *cb_ctx);
void vt_vk_destroy(vt_vk_session_t *s);

#endif /* VT_HWDEC_H */
