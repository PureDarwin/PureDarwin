// AVCaptureConvert.h - camera frames into the pixel formats a video data output asks for
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef AVCAPTURECONVERT_H
#define AVCAPTURECONVERT_H

#include <CoreVideo/CVPixelBuffer.h>
#include <stdint.h>
#include <stddef.h>

// a frame from the camera as it came, 'yuvs', '2vuy', '420v' or 'dmb1', into a new pixel buffer of the format
// asked for ('BGRA', 0x20 ARGB, '2vuy', 'yuvs', '420v' or '420f'). NULL when the frame is short or will not decode
CVPixelBufferRef AVCaptureCreatePixelBuffer(const void *data, size_t length, uint32_t pixel, uint32_t width, uint32_t height,
                                            OSType outFormat);

#endif
