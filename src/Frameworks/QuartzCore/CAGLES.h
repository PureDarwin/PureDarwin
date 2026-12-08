// CAGLES.h - OpenGL ES 3.0 behind CARenderer's GL table: the fixed-function calls the layer walk makes, as shaders and a matrix stack
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "CAGLOps.h"
#import <Onyx2D/O2GLESDevice.h>

typedef struct CAGLESTarget CAGLESTarget;

// a target of the given pixel size on the shared ES device, NULL when there is none: colour texture, depth and stencil
CAGLESTarget *CAGLESTargetCreate(int width,int height);
void CAGLESTargetDestroy(CAGLESTarget *target);

// makes the device current and binds the target, with the matrix state a frame starts from
int CAGLESBegin(CAGLESTarget *target);

// the ES table, valid while a frame is being drawn
const struct CAGLOps *CAGLESOps(void);

// the colour texture's name on the device, and a read of its pixels as RGBA, bottom row first
unsigned CAGLESTargetTexture(CAGLESTarget *target);
int CAGLESTargetRead(CAGLESTarget *target,void *rgba);

// the picture's top row is the first row of the texture and of a read, as the rows of a window's pixels run
void CAGLESTargetSetFlipped(CAGLESTarget *target,int flipped);

// puts back the GL state the walk changed, after each frame
void CAGLESEnd(void);

// the ES texture made a view of a dma-buf, 0 when it cannot
int CAGLESImportTexture(unsigned texture,const struct O2GLESDMABuf *buf,int width,int height);

// the target's colour texture as a dma-buf (made once, the descriptor stays the target's), finished on the GPU, and its buffer id, 0 when never exported
int CAGLESTargetExport(CAGLESTarget *target,struct O2GLESDMABuf *out,unsigned long long *bufferID);
unsigned long long CAGLESTargetBufferID(CAGLESTarget *target);
