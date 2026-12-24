// AGL.c - the Carbon OpenGL interface, on a system that has no Carbon drawables to give it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// no pixel format is ever found, so there is never a context, apps that link this draw through NSOpenGL
#include <stddef.h>

typedef unsigned char GLboolean;
typedef struct PDAGLPixelFormat *AGLPixelFormat;
typedef struct PDAGLContext *AGLContext;

enum { AGL_NO_ERROR = 0, AGL_BAD_PIXELFMT = 10002, AGL_BAD_CONTEXT = 10004 };

static _Thread_local unsigned lastError;

static GLboolean fail(unsigned error)
{
    lastError = error;
    return 0;
}

// reading the error clears it
unsigned aglGetError(void)
{
    unsigned error = lastError;

    lastError = AGL_NO_ERROR;
    return error;
}

const unsigned char *aglErrorString(unsigned code)
{
    return (const unsigned char *)(code == AGL_NO_ERROR ? "no error" : code == AGL_BAD_PIXELFMT ? "no fitting pixel format" :
        code == AGL_BAD_CONTEXT ? "not a context" : "unknown error");
}

AGLPixelFormat aglChoosePixelFormat(const void *devices, int count, const int *attributes)
{
    (void)devices, (void)count, (void)attributes;
    fail(AGL_BAD_PIXELFMT);
    return NULL;
}

AGLPixelFormat aglNextPixelFormat(AGLPixelFormat format)
{
    (void)format;
    return NULL;
}

void aglDestroyPixelFormat(AGLPixelFormat format)
{
    (void)format;
}

GLboolean aglDescribePixelFormat(AGLPixelFormat format, int attribute, int *value)
{
    (void)format, (void)attribute, (void)value;
    return fail(AGL_BAD_PIXELFMT);
}

AGLContext aglCreateContext(AGLPixelFormat format, AGLContext share)
{
    (void)format, (void)share;
    fail(AGL_BAD_PIXELFMT);
    return NULL;
}

GLboolean aglDestroyContext(AGLContext context)
{
    (void)context;
    return fail(AGL_BAD_CONTEXT);
}

GLboolean aglUpdateContext(AGLContext context)
{
    (void)context;
    return fail(AGL_BAD_CONTEXT);
}

// no context may be made current, only taken away
GLboolean aglSetCurrentContext(AGLContext context)
{
    return context == NULL ? 1 : fail(AGL_BAD_CONTEXT);
}

AGLContext aglGetCurrentContext(void)
{
    return NULL;
}

GLboolean aglSetDrawable(AGLContext context, void *drawable)
{
    (void)context, (void)drawable;
    return fail(AGL_BAD_CONTEXT);
}

void aglSwapBuffers(AGLContext context)
{
    (void)context;
    fail(AGL_BAD_CONTEXT);
}

GLboolean aglSetInteger(AGLContext context, unsigned name, const int *values)
{
    (void)context, (void)name, (void)values;
    return fail(AGL_BAD_CONTEXT);
}

GLboolean aglGetInteger(AGLContext context, unsigned name, int *values)
{
    (void)context, (void)name, (void)values;
    return fail(AGL_BAD_CONTEXT);
}
