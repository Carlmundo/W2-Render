#pragma once
#include <windows.h>
#include <GL/gl.h>
#include <cstddef>
#include <cstdint>

// Minimal OpenGL 3.3 + WGL extension types & constants (self-contained, zero external headers)
#ifndef APIENTRYP
#define APIENTRYP APIENTRY *
#endif

using GLchar = char;
using GLsizeiptr = ptrdiff_t;
using GLintptr = ptrdiff_t;

// WGL_ARB_pixel_format / WGL_ARB_multisample / WGL_ARB_create_context
#define WGL_DRAW_TO_WINDOW_ARB             0x2001
#define WGL_SWAP_METHOD_ARB                0x2007
#define WGL_SUPPORT_OPENGL_ARB             0x2010
#define WGL_DOUBLE_BUFFER_ARB              0x2011
#define WGL_PIXEL_TYPE_ARB                 0x2013
#define WGL_COLOR_BITS_ARB                 0x2014
#define WGL_ALPHA_BITS_ARB                 0x201B
#define WGL_DEPTH_BITS_ARB                 0x2022
#define WGL_STENCIL_BITS_ARB               0x2023
#define WGL_SWAP_COPY_ARB                  0x2029
#define WGL_TYPE_RGBA_ARB                  0x202B
#define WGL_SAMPLE_BUFFERS_ARB             0x2041
#define WGL_SAMPLES_ARB                    0x2042
#define WGL_CONTEXT_MAJOR_VERSION_ARB      0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB      0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB       0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB   0x00000001

// OpenGL 2.0 / 3.0 / 3.3 constants
#define GL_CLAMP_TO_EDGE                   0x812F
#define GL_TEXTURE0                        0x84C0
#define GL_ARRAY_BUFFER                    0x8892
#define GL_STATIC_DRAW                     0x88E4
#define GL_DYNAMIC_DRAW                    0x88E8
#define GL_STREAM_DRAW                     0x88E0
#define GL_FRAGMENT_SHADER                 0x8B30
#define GL_VERTEX_SHADER                   0x8B31
#define GL_COMPILE_STATUS                  0x8B81
#define GL_LINK_STATUS                     0x8B82
#define GL_INFO_LOG_LENGTH                 0x8B84
#define GL_RGBA8                           0x8058
#define GL_FRAMEBUFFER                     0x8D40
#define GL_COLOR_ATTACHMENT0               0x8CE0
#define GL_FRAMEBUFFER_COMPLETE            0x8CD5

// WGL function typedefs
using PFNWGLCHOOSEPIXELFORMATARBPROC = BOOL (WINAPI*)(HDC, const int*, const FLOAT*, UINT, int*, UINT*);
using PFNWGLCREATECONTEXTATTRIBSARBPROC = HGLRC (WINAPI*)(HDC, HGLRC, const int*);
using PFNWGLSWAPINTERVALEXTPROC = BOOL (WINAPI*)(int);

// GL function typedefs
using PFNGLACTIVETEXTUREPROC = void (APIENTRYP)(GLenum);
using PFNGLGENBUFFERSPROC = void (APIENTRYP)(GLsizei, GLuint*);
using PFNGLDELETEBUFFERSPROC = void (APIENTRYP)(GLsizei, const GLuint*);
using PFNGLBINDBUFFERPROC = void (APIENTRYP)(GLenum, GLuint);
using PFNGLBUFFERDATAPROC = void (APIENTRYP)(GLenum, GLsizeiptr, const void*, GLenum);
using PFNGLBUFFERSUBDATAPROC = void (APIENTRYP)(GLenum, GLintptr, GLsizeiptr, const void*);
using PFNGLGENVERTEXARRAYSPROC = void (APIENTRYP)(GLsizei, GLuint*);
using PFNGLDELETEVERTEXARRAYSPROC = void (APIENTRYP)(GLsizei, const GLuint*);
using PFNGLBINDVERTEXARRAYPROC = void (APIENTRYP)(GLuint);
using PFNGLENABLEVERTEXATTRIBARRAYPROC = void (APIENTRYP)(GLuint);
using PFNGLDISABLEVERTEXATTRIBARRAYPROC = void (APIENTRYP)(GLuint);
using PFNGLVERTEXATTRIBPOINTERPROC = void (APIENTRYP)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
using PFNGLCREATESHADERPROC = GLuint (APIENTRYP)(GLenum);
using PFNGLDELETESHADERPROC = void (APIENTRYP)(GLuint);
using PFNGLSHADERSOURCEPROC = void (APIENTRYP)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using PFNGLCOMPILESHADERPROC = void (APIENTRYP)(GLuint);
using PFNGLGETSHADERIVPROC = void (APIENTRYP)(GLuint, GLenum, GLint*);
using PFNGLGETSHADERINFOLOGPROC = void (APIENTRYP)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFNGLCREATEPROGRAMPROC = GLuint (APIENTRYP)(void);
using PFNGLDELETEPROGRAMPROC = void (APIENTRYP)(GLuint);
using PFNGLATTACHSHADERPROC = void (APIENTRYP)(GLuint, GLuint);
using PFNGLLINKPROGRAMPROC = void (APIENTRYP)(GLuint);
using PFNGLGETPROGRAMIVPROC = void (APIENTRYP)(GLuint, GLenum, GLint*);
using PFNGLGETPROGRAMINFOLOGPROC = void (APIENTRYP)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFNGLUSEPROGRAMPROC = void (APIENTRYP)(GLuint);
using PFNGLGETUNIFORMLOCATIONPROC = GLint (APIENTRYP)(GLuint, const GLchar*);
using PFNGLBINDATTRIBLOCATIONPROC = void (APIENTRYP)(GLuint, GLuint, const GLchar*);
using PFNGLUNIFORM1IPROC = void (APIENTRYP)(GLint, GLint);
using PFNGLUNIFORM1FPROC = void (APIENTRYP)(GLint, GLfloat);
using PFNGLUNIFORM2FPROC = void (APIENTRYP)(GLint, GLfloat, GLfloat);
using PFNGLUNIFORM4FPROC = void (APIENTRYP)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
using PFNGLGENFRAMEBUFFERSPROC = void (APIENTRYP)(GLsizei, GLuint*);
using PFNGLDELETEFRAMEBUFFERSPROC = void (APIENTRYP)(GLsizei, const GLuint*);
using PFNGLBINDFRAMEBUFFERPROC = void (APIENTRYP)(GLenum, GLuint);
using PFNGLFRAMEBUFFERTEXTURE2DPROC = void (APIENTRYP)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFNGLCHECKFRAMEBUFFERSTATUSPROC = GLenum (APIENTRYP)(GLenum);

namespace GL {

extern PFNWGLCHOOSEPIXELFORMATARBPROC           wglChoosePixelFormatARB;
extern PFNWGLCREATECONTEXTATTRIBSARBPROC        wglCreateContextAttribsARB;
extern PFNWGLSWAPINTERVALEXTPROC                wglSwapIntervalEXT;

extern PFNGLACTIVETEXTUREPROC                   ActiveTexture;
extern PFNGLGENBUFFERSPROC                      GenBuffers;
extern PFNGLDELETEBUFFERSPROC                   DeleteBuffers;
extern PFNGLBINDBUFFERPROC                      BindBuffer;
extern PFNGLBUFFERDATAPROC                      BufferData;
extern PFNGLBUFFERSUBDATAPROC                   BufferSubData;
extern PFNGLGENVERTEXARRAYSPROC                 GenVertexArrays;
extern PFNGLDELETEVERTEXARRAYSPROC              DeleteVertexArrays;
extern PFNGLBINDVERTEXARRAYPROC                 BindVertexArray;
extern PFNGLENABLEVERTEXATTRIBARRAYPROC         EnableVertexAttribArray;
extern PFNGLDISABLEVERTEXATTRIBARRAYPROC        DisableVertexAttribArray;
extern PFNGLVERTEXATTRIBPOINTERPROC             VertexAttribPointer;
extern PFNGLCREATESHADERPROC                    CreateShader;
extern PFNGLDELETESHADERPROC                    DeleteShader;
extern PFNGLSHADERSOURCEPROC                    ShaderSource;
extern PFNGLCOMPILESHADERPROC                   CompileShader;
extern PFNGLGETSHADERIVPROC                     GetShaderiv;
extern PFNGLGETSHADERINFOLOGPROC                GetShaderInfoLog;
extern PFNGLCREATEPROGRAMPROC                   CreateProgram;
extern PFNGLDELETEPROGRAMPROC                   DeleteProgram;
extern PFNGLATTACHSHADERPROC                    AttachShader;
extern PFNGLLINKPROGRAMPROC                     LinkProgram;
extern PFNGLGETPROGRAMIVPROC                    GetProgramiv;
extern PFNGLGETPROGRAMINFOLOGPROC               GetProgramInfoLog;
extern PFNGLUSEPROGRAMPROC                      UseProgram;
extern PFNGLGETUNIFORMLOCATIONPROC              GetUniformLocation;
extern PFNGLBINDATTRIBLOCATIONPROC              BindAttribLocation;
extern PFNGLUNIFORM1IPROC                       Uniform1i;
extern PFNGLUNIFORM1FPROC                       Uniform1f;
extern PFNGLUNIFORM2FPROC                       Uniform2f;
extern PFNGLUNIFORM4FPROC                       Uniform4f;
extern PFNGLGENFRAMEBUFFERSPROC                 GenFramebuffers;
extern PFNGLDELETEFRAMEBUFFERSPROC              DeleteFramebuffers;
extern PFNGLBINDFRAMEBUFFERPROC                 BindFramebuffer;
extern PFNGLFRAMEBUFFERTEXTURE2DPROC            FramebufferTexture2D;
extern PFNGLCHECKFRAMEBUFFERSTATUSPROC          CheckFramebufferStatus;

bool LoadWglExtensions();
bool LoadGl20Functions();
bool LoadGl33Functions();
bool HasFboSupport();
void LoadOptionalSwapInterval();

} // namespace GL
