/* The OpenGL ES 2/3 C ABI matches the host's. The simulator uses a surfaceless EGL context. */
#include <SDL3/SDL.h>
#include <EGL/egl.h>
#include <pthread.h>
#include "runtime.h"

static EGLDisplay display;
static EGLConfig config;
static PFNEGLCREATECONTEXTPROC create_context;
static PFNEGLDESTROYCONTEXTPROC destroy_context;
static PFNEGLMAKECURRENTPROC make_current;

ISIM_GUEST_ABI static void *gles_create(int version, void *share) {
    if (!config || (version != 2 && version != 3)) return NULL;
    const EGLint attr[] = { EGL_CONTEXT_CLIENT_VERSION, version, EGL_NONE };
    return create_context(display, config, share, attr);
}
ISIM_GUEST_ABI static int gles_current(void *ctx) {
    return config && make_current(display, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx);
}
ISIM_GUEST_ABI static void gles_destroy(void *ctx) { if (ctx) destroy_context(display, ctx); }

#define GL(name) { "_" #name, NULL, "passthrough" },
static struct shim symbols[] = {
    { "_isim_gles_create", gles_create, "isim" }, { "_isim_gles_current", gles_current, "isim" },
    { "_isim_gles_destroy", gles_destroy, "isim" },
    GL(glActiveTexture) GL(glAttachShader) GL(glBindAttribLocation) GL(glBindBuffer) GL(glBindFramebuffer)
    GL(glBindRenderbuffer) GL(glBindTexture) GL(glBlendColor) GL(glBlendEquation) GL(glBlendEquationSeparate)
    GL(glBlendFunc) GL(glBlendFuncSeparate) GL(glBufferData) GL(glBufferSubData) GL(glCheckFramebufferStatus) GL(glClear)
    GL(glClearColor) GL(glClearDepthf) GL(glClearStencil) GL(glColorMask) GL(glCompileShader) GL(glCompressedTexImage2D)
    GL(glCompressedTexSubImage2D) GL(glCopyTexImage2D) GL(glCopyTexSubImage2D) GL(glCreateProgram) GL(glCreateShader)
    GL(glCullFace) GL(glDeleteBuffers) GL(glDeleteFramebuffers) GL(glDeleteProgram) GL(glDeleteRenderbuffers)
    GL(glDeleteShader) GL(glDeleteTextures) GL(glDepthFunc) GL(glDepthMask) GL(glDepthRangef) GL(glDetachShader)
    GL(glDisable) GL(glDisableVertexAttribArray) GL(glDrawArrays) GL(glDrawElements) GL(glEnable)
    GL(glEnableVertexAttribArray) GL(glFinish) GL(glFlush) GL(glFramebufferRenderbuffer) GL(glFramebufferTexture2D)
    GL(glFrontFace) GL(glGenBuffers) GL(glGenerateMipmap) GL(glGenFramebuffers) GL(glGenRenderbuffers) GL(glGenTextures)
    GL(glGetActiveAttrib) GL(glGetActiveUniform) GL(glGetAttachedShaders) GL(glGetAttribLocation) GL(glGetBooleanv)
    GL(glGetBufferParameteriv) GL(glGetError) GL(glGetFloatv) GL(glGetFramebufferAttachmentParameteriv) GL(glGetIntegerv)
    GL(glGetProgramiv) GL(glGetProgramInfoLog) GL(glGetRenderbufferParameteriv) GL(glGetShaderiv) GL(glGetShaderInfoLog)
    GL(glGetShaderPrecisionFormat) GL(glGetShaderSource) GL(glGetString) GL(glGetTexParameterfv) GL(glGetTexParameteriv)
    GL(glGetUniformfv) GL(glGetUniformiv) GL(glGetUniformLocation) GL(glGetVertexAttribfv) GL(glGetVertexAttribiv)
    GL(glGetVertexAttribPointerv) GL(glHint) GL(glIsBuffer) GL(glIsEnabled) GL(glIsFramebuffer) GL(glIsProgram)
    GL(glIsRenderbuffer) GL(glIsShader) GL(glIsTexture) GL(glLineWidth) GL(glLinkProgram) GL(glPixelStorei)
    GL(glPolygonOffset) GL(glReadPixels) GL(glReleaseShaderCompiler) GL(glRenderbufferStorage) GL(glSampleCoverage)
    GL(glScissor) GL(glShaderBinary) GL(glShaderSource) GL(glStencilFunc) GL(glStencilFuncSeparate) GL(glStencilMask)
    GL(glStencilMaskSeparate) GL(glStencilOp) GL(glStencilOpSeparate) GL(glTexImage2D) GL(glTexParameterf)
    GL(glTexParameterfv) GL(glTexParameteri) GL(glTexParameteriv) GL(glTexSubImage2D) GL(glUniform1f) GL(glUniform1fv)
    GL(glUniform1i) GL(glUniform1iv) GL(glUniform2f) GL(glUniform2fv) GL(glUniform2i) GL(glUniform2iv) GL(glUniform3f)
    GL(glUniform3fv) GL(glUniform3i) GL(glUniform3iv) GL(glUniform4f) GL(glUniform4fv) GL(glUniform4i) GL(glUniform4iv)
    GL(glUniformMatrix2fv) GL(glUniformMatrix3fv) GL(glUniformMatrix4fv) GL(glUseProgram) GL(glValidateProgram)
    GL(glVertexAttrib1f) GL(glVertexAttrib1fv) GL(glVertexAttrib2f) GL(glVertexAttrib2fv) GL(glVertexAttrib3f)
    GL(glVertexAttrib3fv) GL(glVertexAttrib4f) GL(glVertexAttrib4fv) GL(glVertexAttribPointer) GL(glViewport)
    GL(glReadBuffer) GL(glDrawRangeElements) GL(glTexImage3D) GL(glTexSubImage3D) GL(glCopyTexSubImage3D)
    GL(glCompressedTexImage3D) GL(glCompressedTexSubImage3D) GL(glGenQueries) GL(glDeleteQueries) GL(glIsQuery)
    GL(glBeginQuery) GL(glEndQuery) GL(glGetQueryiv) GL(glGetQueryObjectuiv) GL(glUnmapBuffer) GL(glGetBufferPointerv)
    GL(glDrawBuffers) GL(glUniformMatrix2x3fv) GL(glUniformMatrix3x2fv) GL(glUniformMatrix2x4fv) GL(glUniformMatrix4x2fv)
    GL(glUniformMatrix3x4fv) GL(glUniformMatrix4x3fv) GL(glBlitFramebuffer) GL(glRenderbufferStorageMultisample)
    GL(glFramebufferTextureLayer) GL(glMapBufferRange) GL(glFlushMappedBufferRange) GL(glBindVertexArray)
    GL(glDeleteVertexArrays) GL(glGenVertexArrays) GL(glIsVertexArray) GL(glGetIntegeri_v) GL(glBeginTransformFeedback)
    GL(glEndTransformFeedback) GL(glBindBufferRange) GL(glBindBufferBase) GL(glTransformFeedbackVaryings)
    GL(glGetTransformFeedbackVarying) GL(glVertexAttribIPointer) GL(glGetVertexAttribIiv) GL(glGetVertexAttribIuiv)
    GL(glVertexAttribI4i) GL(glVertexAttribI4ui) GL(glVertexAttribI4iv) GL(glVertexAttribI4uiv) GL(glGetUniformuiv)
    GL(glGetFragDataLocation) GL(glUniform1ui) GL(glUniform2ui) GL(glUniform3ui) GL(glUniform4ui) GL(glUniform1uiv)
    GL(glUniform2uiv) GL(glUniform3uiv) GL(glUniform4uiv) GL(glClearBufferiv) GL(glClearBufferuiv) GL(glClearBufferfv)
    GL(glClearBufferfi) GL(glGetStringi) GL(glCopyBufferSubData) GL(glGetUniformIndices) GL(glGetActiveUniformsiv)
    GL(glGetUniformBlockIndex) GL(glGetActiveUniformBlockiv) GL(glGetActiveUniformBlockName) GL(glUniformBlockBinding)
    GL(glDrawArraysInstanced) GL(glDrawElementsInstanced) GL(glFenceSync) GL(glIsSync) GL(glDeleteSync) GL(glClientWaitSync)
    GL(glWaitSync) GL(glGetInteger64v) GL(glGetSynciv) GL(glGetInteger64i_v) GL(glGetBufferParameteri64v) GL(glGenSamplers)
    GL(glDeleteSamplers) GL(glIsSampler) GL(glBindSampler) GL(glSamplerParameteri) GL(glSamplerParameteriv)
    GL(glSamplerParameterf) GL(glSamplerParameterfv) GL(glGetSamplerParameteriv) GL(glGetSamplerParameterfv)
    GL(glVertexAttribDivisor) GL(glBindTransformFeedback) GL(glDeleteTransformFeedbacks) GL(glGenTransformFeedbacks)
    GL(glIsTransformFeedback) GL(glPauseTransformFeedback) GL(glResumeTransformFeedback) GL(glGetProgramBinary)
    GL(glProgramBinary) GL(glProgramParameteri) GL(glInvalidateFramebuffer) GL(glInvalidateSubFramebuffer)
    GL(glTexStorage2D) GL(glTexStorage3D) GL(glGetInternalformativ) GL(glLabelObjectEXT) GL(glDiscardFramebufferEXT)
    GL(glResolveMultisampleFramebufferAPPLE)
};
#undef GL

static void init_gles(void) {
    SDL_SharedObject *lib = SDL_LoadObject("libEGL.so.1");
    if (!lib) return;
#define LOAD(type, name) ((type)SDL_LoadFunction(lib, #name))
    PFNEGLGETPROCADDRESSPROC proc = LOAD(PFNEGLGETPROCADDRESSPROC, eglGetProcAddress);
    PFNEGLGETPLATFORMDISPLAYPROC platform = LOAD(PFNEGLGETPLATFORMDISPLAYPROC, eglGetPlatformDisplay);
    PFNEGLINITIALIZEPROC init = LOAD(PFNEGLINITIALIZEPROC, eglInitialize);
    PFNEGLCHOOSECONFIGPROC choose = LOAD(PFNEGLCHOOSECONFIGPROC, eglChooseConfig);
    create_context = LOAD(PFNEGLCREATECONTEXTPROC, eglCreateContext);
    destroy_context = LOAD(PFNEGLDESTROYCONTEXTPROC, eglDestroyContext);
    make_current = LOAD(PFNEGLMAKECURRENTPROC, eglMakeCurrent);
#undef LOAD
    if (!proc || !platform || !init || !choose || !create_context || !destroy_context || !make_current) return;
    for (size_t i = 0; i < SDL_arraysize(symbols); ++i)
        if (!symbols[i].addr) symbols[i].addr = proc(symbols[i].name + 1);
    display = platform(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, EGL_DEFAULT_DISPLAY, NULL);
    if (!display || !init(display, NULL, NULL)) return;
    const EGLint attributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
    EGLint count;
    if (!choose(display, attributes, &config, 1, &count) || !count) config = NULL;
}
static void load_gles(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, init_gles);
}
const struct host_lib host_gles = { "/usr/lib/libisim_gles.dylib", symbols, SDL_arraysize(symbols), load_gles };
