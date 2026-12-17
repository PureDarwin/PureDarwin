// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * OpenGL.framework - <OpenGL/gl.h>.
 *
 * PureDarwin's GL comes from Mesa, whose headers are installed at
 * /usr/include/GL. Forward rather than vendor a second copy, so the framework
 * and a direct -I/usr/include GL user always agree.
 */

#ifndef _PUREDARWIN_OPENGL_GL_H
#define _PUREDARWIN_OPENGL_GL_H

#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1
#endif
#include <GL/gl.h>
#include <GL/glext.h>

#endif
