#include "gl_loader.h"
#include "config.h"

namespace GL {

PFNWGLCHOOSEPIXELFORMATARBPROC           wglChoosePixelFormatARB = nullptr;
PFNWGLCREATECONTEXTATTRIBSARBPROC        wglCreateContextAttribsARB = nullptr;
PFNWGLSWAPINTERVALEXTPROC                wglSwapIntervalEXT = nullptr;

PFNGLACTIVETEXTUREPROC                   ActiveTexture = nullptr;
PFNGLGENBUFFERSPROC                      GenBuffers = nullptr;
PFNGLDELETEBUFFERSPROC                   DeleteBuffers = nullptr;
PFNGLBINDBUFFERPROC                      BindBuffer = nullptr;
PFNGLBUFFERDATAPROC                      BufferData = nullptr;
PFNGLBUFFERSUBDATAPROC                   BufferSubData = nullptr;
PFNGLGENVERTEXARRAYSPROC                 GenVertexArrays = nullptr;
PFNGLDELETEVERTEXARRAYSPROC              DeleteVertexArrays = nullptr;
PFNGLBINDVERTEXARRAYPROC                 BindVertexArray = nullptr;
PFNGLENABLEVERTEXATTRIBARRAYPROC         EnableVertexAttribArray = nullptr;
PFNGLDISABLEVERTEXATTRIBARRAYPROC        DisableVertexAttribArray = nullptr;
PFNGLVERTEXATTRIBPOINTERPROC             VertexAttribPointer = nullptr;
PFNGLCREATESHADERPROC                    CreateShader = nullptr;
PFNGLDELETESHADERPROC                    DeleteShader = nullptr;
PFNGLSHADERSOURCEPROC                    ShaderSource = nullptr;
PFNGLCOMPILESHADERPROC                   CompileShader = nullptr;
PFNGLGETSHADERIVPROC                     GetShaderiv = nullptr;
PFNGLGETSHADERINFOLOGPROC                GetShaderInfoLog = nullptr;
PFNGLCREATEPROGRAMPROC                   CreateProgram = nullptr;
PFNGLDELETEPROGRAMPROC                   DeleteProgram = nullptr;
PFNGLATTACHSHADERPROC                    AttachShader = nullptr;
PFNGLLINKPROGRAMPROC                     LinkProgram = nullptr;
PFNGLGETPROGRAMIVPROC                    GetProgramiv = nullptr;
PFNGLGETPROGRAMINFOLOGPROC               GetProgramInfoLog = nullptr;
PFNGLUSEPROGRAMPROC                      UseProgram = nullptr;
PFNGLGETUNIFORMLOCATIONPROC              GetUniformLocation = nullptr;
PFNGLBINDATTRIBLOCATIONPROC              BindAttribLocation = nullptr;
PFNGLUNIFORM1IPROC                       Uniform1i = nullptr;
PFNGLUNIFORM1FPROC                       Uniform1f = nullptr;
PFNGLUNIFORM2FPROC                       Uniform2f = nullptr;
PFNGLUNIFORM4FPROC                       Uniform4f = nullptr;
PFNGLGENFRAMEBUFFERSPROC                 GenFramebuffers = nullptr;
PFNGLDELETEFRAMEBUFFERSPROC              DeleteFramebuffers = nullptr;
PFNGLBINDFRAMEBUFFERPROC                 BindFramebuffer = nullptr;
PFNGLFRAMEBUFFERTEXTURE2DPROC            FramebufferTexture2D = nullptr;
PFNGLCHECKFRAMEBUFFERSTATUSPROC          CheckFramebufferStatus = nullptr;

static void* GetAnyGLFunc(const char* name) {
    void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
    if (p == nullptr || p == reinterpret_cast<void*>(1) ||
        p == reinterpret_cast<void*>(2) || p == reinterpret_cast<void*>(3) ||
        p == reinterpret_cast<void*>(-1)) {
        HMODULE mod = GetModuleHandleA("opengl32.dll");
        if (mod) p = reinterpret_cast<void*>(GetProcAddress(mod, name));
    }
    return p;
}

bool LoadWglExtensions() {
    wglChoosePixelFormatARB = reinterpret_cast<PFNWGLCHOOSEPIXELFORMATARBPROC>(
        GetAnyGLFunc("wglChoosePixelFormatARB"));
    wglCreateContextAttribsARB = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(
        GetAnyGLFunc("wglCreateContextAttribsARB"));
    wglSwapIntervalEXT = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(
        GetAnyGLFunc("wglSwapIntervalEXT"));
    return wglChoosePixelFormatARB != nullptr && wglCreateContextAttribsARB != nullptr;
}

void LoadOptionalSwapInterval() {
    wglSwapIntervalEXT = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(
        GetAnyGLFunc("wglSwapIntervalEXT"));
}

static void LoadOptionalFboFunctions() {
    GenFramebuffers = reinterpret_cast<PFNGLGENFRAMEBUFFERSPROC>(GetAnyGLFunc("glGenFramebuffers"));
    DeleteFramebuffers = reinterpret_cast<PFNGLDELETEFRAMEBUFFERSPROC>(GetAnyGLFunc("glDeleteFramebuffers"));
    BindFramebuffer = reinterpret_cast<PFNGLBINDFRAMEBUFFERPROC>(GetAnyGLFunc("glBindFramebuffer"));
    FramebufferTexture2D = reinterpret_cast<PFNGLFRAMEBUFFERTEXTURE2DPROC>(GetAnyGLFunc("glFramebufferTexture2D"));
    CheckFramebufferStatus = reinterpret_cast<PFNGLCHECKFRAMEBUFFERSTATUSPROC>(GetAnyGLFunc("glCheckFramebufferStatus"));

    if (!HasFboSupport()) {
        GenFramebuffers = reinterpret_cast<PFNGLGENFRAMEBUFFERSPROC>(GetAnyGLFunc("glGenFramebuffersEXT"));
        DeleteFramebuffers = reinterpret_cast<PFNGLDELETEFRAMEBUFFERSPROC>(GetAnyGLFunc("glDeleteFramebuffersEXT"));
        BindFramebuffer = reinterpret_cast<PFNGLBINDFRAMEBUFFERPROC>(GetAnyGLFunc("glBindFramebufferEXT"));
        FramebufferTexture2D = reinterpret_cast<PFNGLFRAMEBUFFERTEXTURE2DPROC>(GetAnyGLFunc("glFramebufferTexture2DEXT"));
        CheckFramebufferStatus = reinterpret_cast<PFNGLCHECKFRAMEBUFFERSTATUSPROC>(GetAnyGLFunc("glCheckFramebufferStatusEXT"));
    }
}

bool HasFboSupport() {
    return GenFramebuffers != nullptr &&
           DeleteFramebuffers != nullptr &&
           BindFramebuffer != nullptr &&
           FramebufferTexture2D != nullptr &&
           CheckFramebufferStatus != nullptr;
}

bool LoadGl20Functions() {
#define LOAD_GL(var, type, name) \
    var = reinterpret_cast<type>(GetAnyGLFunc(name)); \
    if (!var) { W2Render::Log("Missing GL 2.0 function: %s", name); return false; }

    LOAD_GL(ActiveTexture,                  PFNGLACTIVETEXTUREPROC,                  "glActiveTexture");
    LOAD_GL(GenBuffers,                     PFNGLGENBUFFERSPROC,                     "glGenBuffers");
    LOAD_GL(DeleteBuffers,                  PFNGLDELETEBUFFERSPROC,                  "glDeleteBuffers");
    LOAD_GL(BindBuffer,                     PFNGLBINDBUFFERPROC,                     "glBindBuffer");
    LOAD_GL(BufferData,                     PFNGLBUFFERDATAPROC,                     "glBufferData");
    LOAD_GL(BufferSubData,                  PFNGLBUFFERSUBDATAPROC,                  "glBufferSubData");
    LOAD_GL(EnableVertexAttribArray,        PFNGLENABLEVERTEXATTRIBARRAYPROC,        "glEnableVertexAttribArray");
    LOAD_GL(DisableVertexAttribArray,       PFNGLDISABLEVERTEXATTRIBARRAYPROC,       "glDisableVertexAttribArray");
    LOAD_GL(VertexAttribPointer,            PFNGLVERTEXATTRIBPOINTERPROC,            "glVertexAttribPointer");
    LOAD_GL(CreateShader,                   PFNGLCREATESHADERPROC,                   "glCreateShader");
    LOAD_GL(DeleteShader,                   PFNGLDELETESHADERPROC,                   "glDeleteShader");
    LOAD_GL(ShaderSource,                   PFNGLSHADERSOURCEPROC,                   "glShaderSource");
    LOAD_GL(CompileShader,                  PFNGLCOMPILESHADERPROC,                  "glCompileShader");
    LOAD_GL(GetShaderiv,                    PFNGLGETSHADERIVPROC,                    "glGetShaderiv");
    LOAD_GL(GetShaderInfoLog,               PFNGLGETSHADERINFOLOGPROC,               "glGetShaderInfoLog");
    LOAD_GL(CreateProgram,                  PFNGLCREATEPROGRAMPROC,                  "glCreateProgram");
    LOAD_GL(DeleteProgram,                  PFNGLDELETEPROGRAMPROC,                  "glDeleteProgram");
    LOAD_GL(AttachShader,                   PFNGLATTACHSHADERPROC,                   "glAttachShader");
    LOAD_GL(LinkProgram,                    PFNGLLINKPROGRAMPROC,                    "glLinkProgram");
    LOAD_GL(GetProgramiv,                   PFNGLGETPROGRAMIVPROC,                   "glGetProgramiv");
    LOAD_GL(GetProgramInfoLog,              PFNGLGETPROGRAMINFOLOGPROC,              "glGetProgramInfoLog");
    LOAD_GL(UseProgram,                     PFNGLUSEPROGRAMPROC,                     "glUseProgram");
    LOAD_GL(GetUniformLocation,             PFNGLGETUNIFORMLOCATIONPROC,             "glGetUniformLocation");
    LOAD_GL(BindAttribLocation,             PFNGLBINDATTRIBLOCATIONPROC,             "glBindAttribLocation");
    LOAD_GL(Uniform1i,                      PFNGLUNIFORM1IPROC,                      "glUniform1i");
    LOAD_GL(Uniform1f,                      PFNGLUNIFORM1FPROC,                      "glUniform1f");
    LOAD_GL(Uniform2f,                      PFNGLUNIFORM2FPROC,                      "glUniform2f");
    LOAD_GL(Uniform4f,                      PFNGLUNIFORM4FPROC,                      "glUniform4f");

#undef LOAD_GL

    LoadOptionalSwapInterval();
    LoadOptionalFboFunctions();
    return true;
}

bool LoadGl33Functions() {
    if (!LoadGl20Functions()) return false;

#define LOAD_GL(var, type, name) \
    var = reinterpret_cast<type>(GetAnyGLFunc(name)); \
    if (!var) { W2Render::Log("Missing GL 3.3 function: %s", name); return false; }

    LOAD_GL(GenVertexArrays,                PFNGLGENVERTEXARRAYSPROC,                "glGenVertexArrays");
    LOAD_GL(DeleteVertexArrays,             PFNGLDELETEVERTEXARRAYSPROC,             "glDeleteVertexArrays");
    LOAD_GL(BindVertexArray,                PFNGLBINDVERTEXARRAYPROC,                "glBindVertexArray");

#undef LOAD_GL
    return true;
}

} // namespace GL
