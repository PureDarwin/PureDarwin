// CAGLOps.h - the GL entry points CARenderer draws with, as a table so one layer walk can render through desktop GL or OpenGL ES
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <OpenGL/gl.h>

#define CAGL_FUNCTIONS(X) \
   X(ActiveTexture) X(AlphaFunc) X(AttachShader) X(BindTexture) X(BlendFunc) X(Clear) X(ClearColor) X(ClearStencil) \
   X(Color4f) X(ColorMask) X(CompileShader) X(CreateProgram) X(CreateShader) X(DeleteTextures) X(DepthFunc) X(DepthMask) X(Disable) \
   X(DisableClientState) X(DrawArrays) X(Enable) X(EnableClientState) X(Flush) X(GenTextures) X(GetFloatv) \
   X(GetIntegerv) X(GetProgramiv) X(GetShaderInfoLog) X(GetShaderiv) X(GetUniformLocation) X(IsEnabled) X(IsTexture) \
   X(LinkProgram) X(LoadIdentity) X(MultMatrixd) X(PixelStorei) X(PopMatrix) X(PushMatrix) X(Scalef) X(Scissor) \
   X(ShaderSource) X(StencilFunc) X(StencilMask) X(StencilOp) X(TexCoordPointer) X(TexImage2D) X(TexParameteri) \
   X(Translatef) X(Uniform1i) X(Uniform3f) X(UniformMatrix3fv) X(UseProgram) X(VertexPointer)

struct CAGLOps {
#define CAGL_MEMBER(name) __typeof__(gl##name) *name;
   CAGL_FUNCTIONS(CAGL_MEMBER)
#undef CAGL_MEMBER
};

// the table of the desktop GL the CGL context provides
extern const struct CAGLOps CAGLDesktopOps;

// the table the walk draws through at the moment, set around each frame
extern const struct CAGLOps *CAGLCurrent;
