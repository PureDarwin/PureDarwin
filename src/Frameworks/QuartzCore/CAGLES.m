#define GL_GLEXT_PROTOTYPES 1
// CAGLES.m - OpenGL ES 3.0 behind CARenderer's GL table
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>
#import <Onyx2D/O2GLESDevice.h>
#import <OpenGL/gl.h>
#import "CAGLES.h"
#include <string.h>
#include <stdlib.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <unistd.h>

#define MATRIX_DEPTH 64
#define TEXTURE_COORD_ARRAY_STATE 0x8078
#define BGRA_EXT 0x80E1

struct CAGLESTarget {
   int width,height;
   int flipped;
   // the colour texture as a dma-buf, made when it is first shown
   struct O2GLESDMABuf dmabuf;
   unsigned long long dmabufID;
   unsigned framebuffer,color,depthStencil;
   // the device generation the names were made under, after a GPU reset they are made again
   unsigned generation;
};

// the entry points the device's table lacks, looked up in the device's own context
static struct {
   void (*DepthFunc)(unsigned);
   void (*DepthMask)(unsigned char);
   unsigned char (*IsEnabled)(unsigned);
   unsigned char (*IsTexture)(unsigned);
   void (*UniformMatrix3fv)(int,int,unsigned char,const float *);
   void (*UniformMatrix4fv)(int,int,unsigned char,const float *);
   void (*Flush)(void);
   void (*StencilMask)(unsigned);
} x;

static struct {
   O2GLESDevice *device;
   const struct O2GLESFunctions *f;
   float stack[MATRIX_DEPTH][16];
   int top;
   float projection[16];
   float color[4];
   const GLfloat *vertices,*texCoords;
   BOOL textureOn,texCoordArrayOn;
   GLuint userProgram;
   GLuint vertexShader,plainProgram,textureProgram;
   GLuint buffers[2];
   BOOL ready,failed;   // failed: the shaders did not build, which a second try would not change
   unsigned generation;
} es;

static const char *vertexSource=
   "#version 300 es\n"
   "layout(location=0) in vec3 pos;\n"
   "layout(location=1) in vec2 uv;\n"
   "uniform mat4 mvp;\n"
   "uniform vec4 color;\n"
   "out vec2 vUV;\n"
   "out vec4 vColor;\n"
   "void main(){ gl_Position=mvp*vec4(pos,1.0); vUV=uv; vColor=color; }\n";

static const char *plainSource=
   "#version 300 es\nprecision highp float;\n"
   "in vec2 vUV; in vec4 vColor; out vec4 fragColor;\n"
   "void main(){ fragColor=vColor; }\n";

static const char *textureSource=
   "#version 300 es\nprecision highp float;\n"
   "uniform sampler2D tex;\n"
   "in vec2 vUV; in vec4 vColor; out vec4 fragColor;\n"
   "void main(){ fragColor=texture(tex,vUV)*vColor; }\n";

// the legacy names of a fragment shader written for the fixed-function pipeline
static const char *legacyHeader=
   "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n"
   "in vec2 vUV; in vec4 vColor; out vec4 fragColor;\n";

static void identity(float *m) {
   memset(m,0,16*sizeof(float));
   m[0]=m[5]=m[10]=m[15]=1;
}

// out=a*b, column-major
static void multiply(float *out,const float *a,const float *b) {
   float r[16];

   for(int c=0;c<4;c++)
    for(int row=0;row<4;row++){
     float s=0;

     for(int k=0;k<4;k++)
      s+=a[k*4+row]*b[c*4+k];
     r[c*4+row]=s;
    }
   memcpy(out,r,sizeof(r));
}

static float *current(void) {
   return es.stack[es.top];
}

static GLuint compile(GLenum type,const char *source) {
   const struct O2GLESFunctions *f=es.f;
   GLuint shader=f->CreateShader(type);
   int ok=0;

   f->ShaderSource(shader,1,&source,NULL);
   f->CompileShader(shader);
   f->GetShaderiv(shader,O2GL_COMPILE_STATUS,&ok);
   if(!ok){
    char log[512]="";

    f->GetShaderInfoLog(shader,sizeof(log),NULL,log);
    NSLog(@"CAGLES: shader failed: %s",log);
    return 0;
   }
   return shader;
}

static GLuint linkProgramWith(GLuint fragment) {
   const struct O2GLESFunctions *f=es.f;
   GLuint program=f->CreateProgram();
   int ok=0;

   f->AttachShader(program,es.vertexShader);
   f->AttachShader(program,fragment);
   f->LinkProgram(program);
   f->GetProgramiv(program,O2GL_LINK_STATUS,&ok);
   return ok ? program : 0;
}

static BOOL prepare(void) {
   // after a GPU reset the programs and buffers went with the lost context, they are built again
   if(es.ready && O2GLESDeviceGeneration(es.device)!=es.generation){
    es.ready=NO;
    es.vertexShader=es.plainProgram=es.textureProgram=0;
    es.buffers[0]=es.buffers[1]=0;
   }
   if(es.ready)
    return YES;
   if(es.failed)
    return NO;
   es.device=O2GLESDeviceShared();
   if(es.device==NULL)
    return NO;
   es.f=O2GLESDeviceFunctions(es.device);
   if(!O2GLESDeviceMakeCurrent(es.device) || !O2GLESDeviceHasBGRA(es.device))
    return NO;
   {
    void *egl=dlopen("/usr/lib/libEGL.1.dylib",RTLD_NOW|RTLD_LOCAL);
    void *(*getProc)(const char *)=egl!=NULL ? dlsym(egl,"eglGetProcAddress") : NULL;

    if(getProc==NULL)
     return NO;
#define XLOAD(name) if((*(void **)&x.name=getProc("gl" #name))==NULL) return NO
    XLOAD(DepthFunc); XLOAD(DepthMask); XLOAD(IsEnabled); XLOAD(IsTexture); XLOAD(UniformMatrix3fv); XLOAD(UniformMatrix4fv); XLOAD(Flush); XLOAD(StencilMask);
#undef XLOAD
   }
   es.vertexShader=compile(O2GL_VERTEX_SHADER,vertexSource);
   GLuint plain=compile(O2GL_FRAGMENT_SHADER,plainSource),textured=compile(O2GL_FRAGMENT_SHADER,textureSource);

   if(es.vertexShader==0 || plain==0 || textured==0){
    // what built is let go, and the failure is remembered
    if(es.vertexShader!=0)
     es.f->DeleteShader(es.vertexShader);
    if(plain!=0)
     es.f->DeleteShader(plain);
    if(textured!=0)
     es.f->DeleteShader(textured);
    es.vertexShader=0;
    es.failed=YES;
    return NO;
   }
   es.plainProgram=linkProgramWith(plain);
   es.textureProgram=linkProgramWith(textured);
   if(es.plainProgram==0 || es.textureProgram==0){
    es.failed=YES;
    return NO;
   }
   es.f->GenBuffers(2,es.buffers);
   es.generation=O2GLESDeviceGeneration(es.device);
   es.ready=YES;
   return YES;
}

static void deleteNames(CAGLESTarget *target);

// the target's texture, depth and framebuffer on the current context
static BOOL makeNames(CAGLESTarget *target) {
   const struct O2GLESFunctions *f=es.f;
   int width=target->width,height=target->height;

   if(!O2GLESDeviceMakeCurrent(es.device))
    return NO;
   target->generation=O2GLESDeviceGeneration(es.device);
   f->GenTextures(1,&target->color);
   f->BindTexture(O2GL_TEXTURE_2D,target->color);
   if(O2GLESDeviceHasBGRA(es.device))
    f->TexImage2D(O2GL_TEXTURE_2D,0,O2GL_BGRA_EXT,width,height,0,O2GL_BGRA_EXT,O2GL_UNSIGNED_BYTE,NULL);
   else
    f->TexImage2D(O2GL_TEXTURE_2D,0,O2GL_RGBA8,width,height,0,GL_RGBA,O2GL_UNSIGNED_BYTE,NULL);
   f->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MIN_FILTER,O2GL_NEAREST);
   f->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MAG_FILTER,O2GL_NEAREST);
   // export before attaching to the FBO: Mesa/virgl can reallocate the backing storage on first dma-buf export
   if(O2GLESDeviceExportTexture(es.device,target->color,&target->dmabuf)){
    static unsigned long long serial;
    target->dmabufID=++serial;
   }
   f->GenRenderbuffers(1,&target->depthStencil);
   f->BindRenderbuffer(O2GL_RENDERBUFFER,target->depthStencil);
   f->RenderbufferStorageMultisample(O2GL_RENDERBUFFER,0,O2GL_DEPTH24_STENCIL8,width,height);
   f->GenFramebuffers(1,&target->framebuffer);
   f->BindFramebuffer(O2GL_FRAMEBUFFER,target->framebuffer);
   f->FramebufferTexture2D(O2GL_FRAMEBUFFER,O2GL_COLOR_ATTACHMENT0,O2GL_TEXTURE_2D,target->color,0);
   f->FramebufferRenderbuffer(O2GL_FRAMEBUFFER,O2GL_DEPTH_STENCIL_ATTACHMENT,O2GL_RENDERBUFFER,target->depthStencil);
   if(f->CheckFramebufferStatus(O2GL_FRAMEBUFFER)!=O2GL_FRAMEBUFFER_COMPLETE){
    deleteNames(target);
    return NO;
   }
   f->BindTexture(O2GL_TEXTURE_2D,0);
   return YES;
}

static void deleteNames(CAGLESTarget *target) {
   // names from before a GPU reset are gone with their context, they are only forgotten
   if(target->generation==O2GLESDeviceGeneration(es.device) && O2GLESDeviceMakeCurrent(es.device)){
    es.f->DeleteFramebuffers(1,&target->framebuffer);
    es.f->DeleteRenderbuffers(1,&target->depthStencil);
    es.f->DeleteTextures(1,&target->color);
   }
   target->framebuffer=target->depthStencil=target->color=0;
   if(target->dmabuf.fd>=0)
    close(target->dmabuf.fd);
   target->dmabuf.fd=-1;
}

// a target made before a GPU reset gets new names on the new context, its picture is drawn again by the next frame
static BOOL refresh(CAGLESTarget *target) {
   if(target->color!=0 && target->generation==O2GLESDeviceGeneration(es.device))
    return YES;
   if(!prepare())
    return NO;
   deleteNames(target);
   return makeNames(target);
}

static int (*captureBinding)(void **);
static void (*restoreBinding)(void *const *);

CAGLESCaller CAGLESSaveCaller(void) {
   static dispatch_once_t once;
   CAGLESCaller caller={{NULL},0};

   dispatch_once(&once,^{
    captureBinding=dlsym(RTLD_DEFAULT,"CGLPDCaptureBinding");
    restoreBinding=dlsym(RTLD_DEFAULT,"CGLPDRestoreBinding");
   });
   // binding[2] is the EGL context, a thread without one has nothing to get back
   caller.saved=captureBinding!=NULL && restoreBinding!=NULL && captureBinding(caller.binding) && caller.binding[2]!=NULL;
   return caller;
}

void CAGLESRestoreCaller(CAGLESCaller *caller) {
   void *now[6];

   if(caller->saved && captureBinding(now) && now[2]!=caller->binding[2])
    restoreBinding(caller->binding);
}

CAGLESTarget *CAGLESTargetCreate(int width,int height) {
   CAGLESTarget *target;

   if(width<=0 || height<=0 || !prepare())
    return NULL;
   target=calloc(1,sizeof(*target));
   if(target==NULL)
    return NULL;
   target->dmabuf.fd=-1;
   target->width=width;
   target->height=height;
   if(!makeNames(target)){
    free(target);
    return NULL;
   }
   return target;
}

void CAGLESTargetDestroy(CAGLESTarget *target) {
   if(target==NULL)
    return;
   CAGLES_KEEP_CALLER;
   deleteNames(target);
   free(target);
}

int CAGLESImportTexture(unsigned texture,const struct O2GLESDMABuf *buf,int width,int height) {
   return O2GLESDeviceImportTexture(es.device,texture,buf,width,height);
}

void CAGLESTargetSetFlipped(CAGLESTarget *target,int flipped) {
   target->flipped=flipped;
}

int CAGLESTargetExport(CAGLESTarget *target,struct O2GLESDMABuf *out,unsigned long long *bufferID) {
   static unsigned long long serial;

   if(!refresh(target))
    return 0;
   if(target->dmabuf.fd<0){
    if(!O2GLESDeviceExportTexture(es.device,target->color,&target->dmabuf))
     return 0;
    target->dmabufID=++serial;
   }
   x.Flush();
   es.f->Finish();
   *out=target->dmabuf;
   *bufferID=target->dmabufID;
   return 1;
}

unsigned long long CAGLESTargetBufferID(CAGLESTarget *target) {
   return target->dmabuf.fd>=0 ? target->dmabufID : 0;
}

unsigned CAGLESTargetTexture(CAGLESTarget *target) {
   return target->color;
}

int CAGLESTargetRead(CAGLESTarget *target,void *rgba) {
   if(!refresh(target) || !O2GLESDeviceMakeCurrent(es.device))
    return 0;
   es.f->BindFramebuffer(O2GL_FRAMEBUFFER,target->framebuffer);
   es.f->PixelStorei(O2GL_PACK_ALIGNMENT,4);
   es.f->ReadPixels(0,0,target->width,target->height,GL_RGBA,O2GL_UNSIGNED_BYTE,rgba);
   return 1;
}

int CAGLESBegin(CAGLESTarget *target) {
   const struct O2GLESFunctions *f;
   float w=target->width,h=target->height,n=-1000,far=1000;
   float yscale=target->flipped?-1:1;

   // each frame of a layer tree asks whether the GPU was reset, the target and programs are then made again
   O2GLESDeviceCheckReset(es.device);
   if(!refresh(target))
    return 0;
   f=es.f;
   if(!O2GLESDeviceMakeCurrent(es.device))
    return 0;
   f->BindFramebuffer(O2GL_FRAMEBUFFER,target->framebuffer);
   f->Viewport(0,0,target->width,target->height);
   // glOrtho(0,w,0,h,-1000,1000)
   memset(es.projection,0,sizeof(es.projection));
   es.projection[0]=2/w;
   es.projection[5]=yscale*2/h;
   es.projection[10]=-2/(far-n);
   es.projection[12]=-1;
   es.projection[13]=-yscale;
   es.projection[14]=-(far+n)/(far-n);
   es.projection[15]=1;
   es.top=0;
   identity(es.stack[0]);
   es.color[0]=es.color[1]=es.color[2]=es.color[3]=1;
   es.textureOn=YES;
   es.texCoordArrayOn=YES;
   es.userProgram=0;
   f->Disable(GL_SCISSOR_TEST);
   f->Disable(GL_STENCIL_TEST);
   return 1;
}

// what the layer walk turned on is turned off, the device is shared with Onyx2D's GPU drawing that expects the defaults
void CAGLESEnd(void) {
   const struct O2GLESFunctions *f=es.f;

   // PD_CA_NO_STATE_RESET=1 leaves it, for showing that the state test catches it
   if(!es.ready || getenv("PD_CA_NO_STATE_RESET")!=NULL)
    return;
   f->Disable(GL_DEPTH_TEST);
   f->Disable(GL_STENCIL_TEST);
   f->Disable(GL_SCISSOR_TEST);
   f->Disable(GL_BLEND);
   x.DepthMask(1);
   x.DepthFunc(GL_LESS);
   x.StencilMask(0xffffffff);
   f->StencilFunc(GL_ALWAYS,0,0xffffffff);
   f->StencilOp(GL_KEEP,GL_KEEP,GL_KEEP);
   f->ColorMask(1,1,1,1);
   f->DisableVertexAttribArray(0);
   f->DisableVertexAttribArray(1);
   f->BindBuffer(O2GL_ARRAY_BUFFER,0);
   f->UseProgram(0);
   f->ActiveTexture(O2GL_TEXTURE0);
   f->BindTexture(O2GL_TEXTURE_2D,0);
   f->BindFramebuffer(O2GL_FRAMEBUFFER,0);
}

static void es_ActiveTexture(GLenum texture) { es.f->ActiveTexture(texture); }
static void es_AlphaFunc(GLenum func,GLclampf ref) { }
static void es_AttachShader(GLuint program,GLuint shader) { es.f->AttachShader(program,shader); }
static void es_BindTexture(GLenum target,GLuint texture) { es.f->BindTexture(target,texture); }
static void es_BlendFunc(GLenum s,GLenum d) { es.f->BlendFunc(s,d); }
static void es_Clear(GLbitfield mask) { es.f->Clear(mask); }
static void es_ClearColor(GLclampf r,GLclampf g,GLclampf b,GLclampf a) { es.f->ClearColor(r,g,b,a); }
static void es_ClearStencil(GLint s) { es.f->ClearStencil(s); }
static void es_Color4f(GLfloat r,GLfloat g,GLfloat b,GLfloat a) { es.color[0]=r; es.color[1]=g; es.color[2]=b; es.color[3]=a; }
static void es_ColorMask(GLboolean r,GLboolean g,GLboolean b,GLboolean a) { es.f->ColorMask(r,g,b,a); }
static void es_CompileShader(GLuint shader) { es.f->CompileShader(shader); }
static GLuint es_CreateProgram(void) { return es.f->CreateProgram(); }
static GLuint es_CreateShader(GLenum type) { return es.f->CreateShader(type); }
static void es_DeleteTextures(GLsizei n,const GLuint *textures) { es.f->DeleteTextures(n,textures); }
static void es_DepthFunc(GLenum func) { x.DepthFunc(func); }
static void es_DepthMask(GLboolean flag) { x.DepthMask(flag); }

static void es_Disable(GLenum cap) {
   if(cap==GL_TEXTURE_2D)
    es.textureOn=NO;
   else
    es.f->Disable(cap);
}

static void es_Enable(GLenum cap) {
   if(cap==GL_TEXTURE_2D)
    es.textureOn=YES;
   else
    es.f->Enable(cap);
}

static void es_DisableClientState(GLenum array) {
   if(array==TEXTURE_COORD_ARRAY_STATE)
    es.texCoordArrayOn=NO;
}

static void es_EnableClientState(GLenum array) {
   if(array==TEXTURE_COORD_ARRAY_STATE)
    es.texCoordArrayOn=YES;
}

static void es_VertexPointer(GLint size,GLenum type,GLsizei stride,const GLvoid *pointer) {
   es.vertices=pointer;
}

static void es_TexCoordPointer(GLint size,GLenum type,GLsizei stride,const GLvoid *pointer) {
   es.texCoords=pointer;
}

static void es_DrawArrays(GLenum mode,GLint first,GLsizei count) {
   const struct O2GLESFunctions *f=es.f;
   BOOL textured=es.textureOn && es.texCoordArrayOn && es.texCoords!=NULL;
   GLuint program=es.userProgram!=0 ? es.userProgram : (textured ? es.textureProgram : es.plainProgram);
   float mvp[16];

   if(count<=0 || es.vertices==NULL)
    return;
   f->UseProgram(program);
   multiply(mvp,es.projection,current());
   int mvpLocation=f->GetUniformLocation(program,"mvp"),colorLocation=f->GetUniformLocation(program,"color");

   x.UniformMatrix4fv(mvpLocation,1,0,mvp);
   f->Uniform4f(colorLocation,es.color[0],es.color[1],es.color[2],es.color[3]);
   if(es.userProgram==0 && textured)
    f->Uniform1i(f->GetUniformLocation(program,"tex"),0);
   f->BindBuffer(O2GL_ARRAY_BUFFER,es.buffers[0]);
   f->BufferData(O2GL_ARRAY_BUFFER,(long)count*3*sizeof(float),es.vertices+first*3,O2GL_STREAM_DRAW);
   f->VertexAttribPointer(0,3,O2GL_FLOAT,0,0,NULL);
   f->EnableVertexAttribArray(0);
   if(textured){
    f->BindBuffer(O2GL_ARRAY_BUFFER,es.buffers[1]);
    f->BufferData(O2GL_ARRAY_BUFFER,(long)count*2*sizeof(float),es.texCoords+first*2,O2GL_STREAM_DRAW);
    f->VertexAttribPointer(1,2,O2GL_FLOAT,0,0,NULL);
    f->EnableVertexAttribArray(1);
   }
   else
    f->DisableVertexAttribArray(1);
   f->DrawArrays(mode,0,count);
   f->BindBuffer(O2GL_ARRAY_BUFFER,0);
}

static void es_Flush(void) { x.Flush(); }
static void es_GenTextures(GLsizei n,GLuint *textures) { es.f->GenTextures(n,textures); }

static void es_GetFloatv(GLenum pname,GLfloat *params) {
   if(pname==GL_MODELVIEW_MATRIX)
    memcpy(params,current(),16*sizeof(float));
   else if(pname==GL_PROJECTION_MATRIX)
    memcpy(params,es.projection,16*sizeof(float));
}

static void es_GetIntegerv(GLenum pname,GLint *params) { es.f->GetIntegerv(pname,params); }
static void es_GetProgramiv(GLuint program,GLenum pname,GLint *params) { es.f->GetProgramiv(program,pname,params); }
static void es_GetShaderInfoLog(GLuint shader,GLsizei max,GLsizei *length,GLchar *log) { es.f->GetShaderInfoLog(shader,max,length,log); }
static void es_GetShaderiv(GLuint shader,GLenum pname,GLint *params) { es.f->GetShaderiv(shader,pname,params); }
static GLint es_GetUniformLocation(GLuint program,const GLchar *name) { return es.f->GetUniformLocation(program,name); }

static GLboolean es_IsEnabled(GLenum cap) {
   return cap==GL_TEXTURE_2D ? es.textureOn : x.IsEnabled(cap);
}

static GLboolean es_IsTexture(GLuint texture) { return x.IsTexture(texture); }

// a program the walk links gets the shared vertex shader, its fragment shader written for the fixed-function pipeline
static void es_LinkProgram(GLuint program) {
   es.f->AttachShader(program,es.vertexShader);
   es.f->LinkProgram(program);
}

static void es_LoadIdentity(void) { identity(current()); }

static void es_MultMatrixd(const GLdouble *m) {
   float f[16];

   for(int i=0;i<16;i++)
    f[i]=(float)m[i];
   multiply(current(),current(),f);
}

static void es_PixelStorei(GLenum pname,GLint param) { es.f->PixelStorei(pname,param); }

static void es_PopMatrix(void) {
   if(es.top>0)
    es.top--;
}

static void es_PushMatrix(void) {
   if(es.top<MATRIX_DEPTH-1){
    memcpy(es.stack[es.top+1],es.stack[es.top],16*sizeof(float));
    es.top++;
   }
}

static void es_Scalef(GLfloat x,GLfloat y,GLfloat z) {
   float *m=current();

   for(int i=0;i<4;i++)
    m[i]*=x, m[4+i]*=y, m[8+i]*=z;
}

static void es_Scissor(GLint x,GLint y,GLsizei w,GLsizei h) { es.f->Scissor(x,y,w,h); }

static NSString *replaceAll(NSString *s,NSString *from,NSString *to) {
   return [s stringByReplacingOccurrencesOfString:from withString:to];
}

static void es_ShaderSource(GLuint shader,GLsizei count,const GLchar *const *strings,const GLint *lengths) {
   NSMutableString *source=[NSMutableString string];

   for(int i=0;i<count;i++)
    [source appendString:[NSString stringWithUTF8String:strings[i]]];
   NSString *translated=replaceAll(replaceAll(replaceAll(replaceAll(source,@"gl_TexCoord[0]",@"vUV"),@"gl_Color",@"vColor"),@"gl_FragColor",@"fragColor"),@"texture2D",@"texture");
   NSString *full=[[NSString stringWithUTF8String:legacyHeader] stringByAppendingString:translated];
   const char *text=[full UTF8String];

   es.f->ShaderSource(shader,1,&text,NULL);
}

static void es_StencilFunc(GLenum func,GLint ref,GLuint mask) { es.f->StencilFunc(func,ref,mask); }
static void es_StencilMask(GLuint mask) { x.StencilMask(mask); }
static void es_StencilOp(GLenum fail,GLenum zfail,GLenum zpass) { es.f->StencilOp(fail,zfail,zpass); }

static void es_TexImage2D(GLenum target,GLint level,GLint internalformat,GLsizei width,GLsizei height,GLint border,GLenum format,GLenum type,const GLvoid *pixels) {
   // the BGRA extension wants its own internal format
   if(format==BGRA_EXT)
    internalformat=BGRA_EXT;
   else if(format==GL_RGBA)
    internalformat=GL_RGBA;
   es.f->TexImage2D(target,level,internalformat,width,height,border,format,type,pixels);
}

static void es_TexParameteri(GLenum target,GLenum pname,GLint param) { es.f->TexParameteri(target,pname,param); }

static void es_Translatef(GLfloat x,GLfloat y,GLfloat z) {
   float *m=current();

   for(int i=0;i<4;i++)
    m[12+i]+=m[i]*x+m[4+i]*y+m[8+i]*z;
}

static void es_Uniform1i(GLint location,GLint v) { es.f->Uniform1i(location,v); }
static void es_Uniform3f(GLint location,GLfloat x,GLfloat y,GLfloat z) { es.f->Uniform3f(location,x,y,z); }
static void es_UniformMatrix3fv(GLint location,GLsizei count,GLboolean transpose,const GLfloat *value) { x.UniformMatrix3fv(location,count,transpose,value); }

static void es_UseProgram(GLuint program) {
   es.userProgram=program;
   es.f->UseProgram(program);
}

const struct CAGLOps *CAGLESOps(void) {
   static const struct CAGLOps ops={
#define CAGL_INIT(name) .name=es_##name,
    CAGL_FUNCTIONS(CAGL_INIT)
#undef CAGL_INIT
   };
   return &ops;
}
