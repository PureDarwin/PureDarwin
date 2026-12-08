// CAGLDesktop.m - the desktop GL table, the entry points as the CGL context's libGL has them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define GL_GLEXT_PROTOTYPES 1
#import <OpenGL/OpenGL.h>
#import "CAGLOps.h"

const struct CAGLOps CAGLDesktopOps={
#define CAGL_INIT(name) .name=gl##name,
   CAGL_FUNCTIONS(CAGL_INIT)
#undef CAGL_INIT
};

const struct CAGLOps *CAGLCurrent=&CAGLDesktopOps;
