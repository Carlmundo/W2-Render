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

// Core WGL / OpenGL 1.1 function typedefs (loaded dynamically from opengl32.dll
// to avoid a static circular import with ddraw.dll on Windows XP)
using PFNWGLCREATECONTEXTPROC = HGLRC (WINAPI*)(HDC);
using PFNWGLDELETECONTEXTPROC = BOOL (WINAPI*)(HGLRC);
using PFNWGLMAKECURRENTPROC = BOOL (WINAPI*)(HDC, HGLRC);
using PFNWGLGETCURRENTCONTEXTPROC = HGLRC (WINAPI*)(void);
using PFNWGLGETPROCADDRESSPROC = PROC (WINAPI*)(LPCSTR);

using PFNGLALPHAFUNCPROC = void (APIENTRYP)(GLenum, GLclampf);
using PFNGLBEGINPROC = void (APIENTRYP)(GLenum);
using PFNGLBINDTEXTUREPROC = void (APIENTRYP)(GLenum, GLuint);
using PFNGLBLENDFUNCPROC = void (APIENTRYP)(GLenum, GLenum);
using PFNGLCLEARPROC = void (APIENTRYP)(GLbitfield);
using PFNGLCLEARCOLORPROC = void (APIENTRYP)(GLclampf, GLclampf, GLclampf, GLclampf);
using PFNGLCOLOR4FPROC = void (APIENTRYP)(GLfloat, GLfloat, GLfloat, GLfloat);
using PFNGLDELETETEXTURESPROC = void (APIENTRYP)(GLsizei, const GLuint*);
using PFNGLDISABLEPROC = void (APIENTRYP)(GLenum);
using PFNGLDRAWARRAYSPROC = void (APIENTRYP)(GLenum, GLint, GLsizei);
using PFNGLENABLEPROC = void (APIENTRYP)(GLenum);
using PFNGLENDPROC = void (APIENTRYP)(void);
using PFNGLFLUSHPROC = void (APIENTRYP)(void);
using PFNGLGENTEXTURESPROC = void (APIENTRYP)(GLsizei, GLuint*);
using PFNGLGETSTRINGPROC = const GLubyte* (APIENTRYP)(GLenum);
using PFNGLLOADIDENTITYPROC = void (APIENTRYP)(void);
using PFNGLMATRIXMODEPROC = void (APIENTRYP)(GLenum);
using PFNGLORTHOPROC = void (APIENTRYP)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
using PFNGLPIXELSTOREIPROC = void (APIENTRYP)(GLenum, GLint);
using PFNGLSCISSORPROC = void (APIENTRYP)(GLint, GLint, GLsizei, GLsizei);
using PFNGLTEXCOORD2FPROC = void (APIENTRYP)(GLfloat, GLfloat);
using PFNGLTEXENVIPROC = void (APIENTRYP)(GLenum, GLenum, GLint);
using PFNGLTEXIMAGE2DPROC = void (APIENTRYP)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid*);
using PFNGLTEXPARAMETERIPROC = void (APIENTRYP)(GLenum, GLenum, GLint);
using PFNGLTEXSUBIMAGE2DPROC = void (APIENTRYP)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid*);
using PFNGLVERTEX2FPROC = void (APIENTRYP)(GLfloat, GLfloat);
using PFNGLVIEWPORTPROC = void (APIENTRYP)(GLint, GLint, GLsizei, GLsizei);

// WGL extension typedefs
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

extern PFNWGLCREATECONTEXTPROC                  p_wglCreateContext;
extern PFNWGLDELETECONTEXTPROC                  p_wglDeleteContext;
extern PFNWGLMAKECURRENTPROC                    p_wglMakeCurrent;
extern PFNWGLGETCURRENTCONTEXTPROC              p_wglGetCurrentContext;
extern PFNWGLGETPROCADDRESSPROC                 p_wglGetProcAddress;

extern PFNGLALPHAFUNCPROC                       p_glAlphaFunc;
extern PFNGLBEGINPROC                           p_glBegin;
extern PFNGLBINDTEXTUREPROC                     p_glBindTexture;
extern PFNGLBLENDFUNCPROC                       p_glBlendFunc;
extern PFNGLCLEARPROC                           p_glClear;
extern PFNGLCLEARCOLORPROC                      p_glClearColor;
extern PFNGLCOLOR4FPROC                         p_glColor4f;
extern PFNGLDELETETEXTURESPROC                  p_glDeleteTextures;
extern PFNGLDISABLEPROC                         p_glDisable;
extern PFNGLDRAWARRAYSPROC                      p_glDrawArrays;
extern PFNGLENABLEPROC                          p_glEnable;
extern PFNGLENDPROC                             p_glEnd;
extern PFNGLFLUSHPROC                           p_glFlush;
extern PFNGLGENTEXTURESPROC                     p_glGenTextures;
extern PFNGLGETSTRINGPROC                       p_glGetString;
extern PFNGLLOADIDENTITYPROC                    p_glLoadIdentity;
extern PFNGLMATRIXMODEPROC                      p_glMatrixMode;
extern PFNGLORTHOPROC                           p_glOrtho;
extern PFNGLPIXELSTOREIPROC                     p_glPixelStorei;
extern PFNGLSCISSORPROC                         p_glScissor;
extern PFNGLTEXCOORD2FPROC                      p_glTexCoord2f;
extern PFNGLTEXENVIPROC                         p_glTexEnvi;
extern PFNGLTEXIMAGE2DPROC                      p_glTexImage2D;
extern PFNGLTEXPARAMETERIPROC                   p_glTexParameteri;
extern PFNGLTEXSUBIMAGE2DPROC                   p_glTexSubImage2D;
extern PFNGLVERTEX2FPROC                        p_glVertex2f;
extern PFNGLVIEWPORTPROC                        p_glViewport;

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

bool LoadOpengl32();
bool LoadWglExtensions();
bool LoadGl20Functions();
bool LoadGl33Functions();
bool HasFboSupport();
void LoadOptionalSwapInterval();

} // namespace GL

#ifndef GL_LOADER_IMPL
#define wglCreateContext      GL::p_wglCreateContext
#define wglDeleteContext      GL::p_wglDeleteContext
#define wglMakeCurrent        GL::p_wglMakeCurrent
#define wglGetCurrentContext  GL::p_wglGetCurrentContext
#define wglGetProcAddress     GL::p_wglGetProcAddress

#define glAlphaFunc       GL::p_glAlphaFunc
#define glBegin           GL::p_glBegin
#define glBindTexture     GL::p_glBindTexture
#define glBlendFunc       GL::p_glBlendFunc
#define glClear           GL::p_glClear
#define glClearColor      GL::p_glClearColor
#define glColor4f         GL::p_glColor4f
#define glDeleteTextures  GL::p_glDeleteTextures
#define glDisable         GL::p_glDisable
#define glDrawArrays      GL::p_glDrawArrays
#define glEnable          GL::p_glEnable
#define glEnd             GL::p_glEnd
#define glFlush           GL::p_glFlush
#define glGenTextures     GL::p_glGenTextures
#define glGetString       GL::p_glGetString
#define glLoadIdentity    GL::p_glLoadIdentity
#define glMatrixMode      GL::p_glMatrixMode
#define glOrtho           GL::p_glOrtho
#define glPixelStorei     GL::p_glPixelStorei
#define glScissor         GL::p_glScissor
#define glTexCoord2f      GL::p_glTexCoord2f
#define glTexEnvi         GL::p_glTexEnvi
#define glTexImage2D      GL::p_glTexImage2D
#define glTexParameteri   GL::p_glTexParameteri
#define glTexSubImage2D   GL::p_glTexSubImage2D
#define glVertex2f        GL::p_glVertex2f
#define glViewport        GL::p_glViewport
#endif
