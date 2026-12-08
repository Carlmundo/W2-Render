#define GL_LOADER_IMPL
#include "gl_loader.h"
#include "config.h"

namespace GL {

static HMODULE g_opengl32Dll = nullptr;
static bool g_opengl32Loaded = false;

PFNWGLCREATECONTEXTPROC                  p_wglCreateContext = nullptr;
PFNWGLDELETECONTEXTPROC                  p_wglDeleteContext = nullptr;
PFNWGLMAKECURRENTPROC                    p_wglMakeCurrent = nullptr;
PFNWGLGETCURRENTCONTEXTPROC              p_wglGetCurrentContext = nullptr;
PFNWGLGETPROCADDRESSPROC                 p_wglGetProcAddress = nullptr;

PFNGLALPHAFUNCPROC                       p_glAlphaFunc = nullptr;
PFNGLBEGINPROC                           p_glBegin = nullptr;
PFNGLBINDTEXTUREPROC                     p_glBindTexture = nullptr;
PFNGLBLENDFUNCPROC                       p_glBlendFunc = nullptr;
PFNGLCLEARPROC                           p_glClear = nullptr;
PFNGLCLEARCOLORPROC                      p_glClearColor = nullptr;
PFNGLCOLOR4FPROC                         p_glColor4f = nullptr;
PFNGLDELETETEXTURESPROC                  p_glDeleteTextures = nullptr;
PFNGLDISABLEPROC                         p_glDisable = nullptr;
PFNGLDRAWARRAYSPROC                      p_glDrawArrays = nullptr;
PFNGLENABLEPROC                          p_glEnable = nullptr;
PFNGLENDPROC                             p_glEnd = nullptr;
PFNGLFLUSHPROC                           p_glFlush = nullptr;
PFNGLGENTEXTURESPROC                     p_glGenTextures = nullptr;
PFNGLGETSTRINGPROC                       p_glGetString = nullptr;
PFNGLLOADIDENTITYPROC                    p_glLoadIdentity = nullptr;
PFNGLMATRIXMODEPROC                      p_glMatrixMode = nullptr;
PFNGLORTHOPROC                           p_glOrtho = nullptr;
PFNGLPIXELSTOREIPROC                     p_glPixelStorei = nullptr;
PFNGLSCISSORPROC                         p_glScissor = nullptr;
PFNGLTEXCOORD2FPROC                      p_glTexCoord2f = nullptr;
PFNGLTEXENVIPROC                         p_glTexEnvi = nullptr;
PFNGLTEXIMAGE2DPROC                      p_glTexImage2D = nullptr;
PFNGLTEXPARAMETERIPROC                   p_glTexParameteri = nullptr;
PFNGLTEXSUBIMAGE2DPROC                   p_glTexSubImage2D = nullptr;
PFNGLVERTEX2FPROC                        p_glVertex2f = nullptr;
PFNGLVIEWPORTPROC                        p_glViewport = nullptr;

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

bool LoadOpengl32() {
    if (g_opengl32Loaded) return true;
    if (!g_opengl32Dll) {
        g_opengl32Dll = LoadLibraryA("opengl32.dll");
        if (!g_opengl32Dll) {
            W2Render::Log("Failed to load opengl32.dll (err=%lu)", GetLastError());
            return false;
        }
    }

#define LOAD_GL11(var, type, name) \
    var = reinterpret_cast<type>(GetProcAddress(g_opengl32Dll, name)); \
    if (!var) { W2Render::Log("Missing opengl32.dll export: %s", name); return false; }

    LOAD_GL11(p_wglCreateContext,     PFNWGLCREATECONTEXTPROC,     "wglCreateContext");
    LOAD_GL11(p_wglDeleteContext,     PFNWGLDELETECONTEXTPROC,     "wglDeleteContext");
    LOAD_GL11(p_wglMakeCurrent,       PFNWGLMAKECURRENTPROC,       "wglMakeCurrent");
    LOAD_GL11(p_wglGetCurrentContext, PFNWGLGETCURRENTCONTEXTPROC, "wglGetCurrentContext");
    LOAD_GL11(p_wglGetProcAddress,    PFNWGLGETPROCADDRESSPROC,    "wglGetProcAddress");

    LOAD_GL11(p_glAlphaFunc,       PFNGLALPHAFUNCPROC,       "glAlphaFunc");
    LOAD_GL11(p_glBegin,           PFNGLBEGINPROC,           "glBegin");
    LOAD_GL11(p_glBindTexture,     PFNGLBINDTEXTUREPROC,     "glBindTexture");
    LOAD_GL11(p_glBlendFunc,       PFNGLBLENDFUNCPROC,       "glBlendFunc");
    LOAD_GL11(p_glClear,           PFNGLCLEARPROC,           "glClear");
    LOAD_GL11(p_glClearColor,      PFNGLCLEARCOLORPROC,      "glClearColor");
    LOAD_GL11(p_glColor4f,         PFNGLCOLOR4FPROC,         "glColor4f");
    LOAD_GL11(p_glDeleteTextures,  PFNGLDELETETEXTURESPROC,  "glDeleteTextures");
    LOAD_GL11(p_glDisable,         PFNGLDISABLEPROC,         "glDisable");
    LOAD_GL11(p_glDrawArrays,      PFNGLDRAWARRAYSPROC,      "glDrawArrays");
    LOAD_GL11(p_glEnable,          PFNGLENABLEPROC,          "glEnable");
    LOAD_GL11(p_glEnd,             PFNGLENDPROC,             "glEnd");
    LOAD_GL11(p_glFlush,           PFNGLFLUSHPROC,           "glFlush");
    LOAD_GL11(p_glGenTextures,     PFNGLGENTEXTURESPROC,     "glGenTextures");
    LOAD_GL11(p_glGetString,       PFNGLGETSTRINGPROC,       "glGetString");
    LOAD_GL11(p_glLoadIdentity,    PFNGLLOADIDENTITYPROC,    "glLoadIdentity");
    LOAD_GL11(p_glMatrixMode,      PFNGLMATRIXMODEPROC,      "glMatrixMode");
    LOAD_GL11(p_glOrtho,           PFNGLORTHOPROC,           "glOrtho");
    LOAD_GL11(p_glPixelStorei,     PFNGLPIXELSTOREIPROC,     "glPixelStorei");
    LOAD_GL11(p_glScissor,         PFNGLSCISSORPROC,         "glScissor");
    LOAD_GL11(p_glTexCoord2f,      PFNGLTEXCOORD2FPROC,      "glTexCoord2f");
    LOAD_GL11(p_glTexEnvi,         PFNGLTEXENVIPROC,         "glTexEnvi");
    LOAD_GL11(p_glTexImage2D,      PFNGLTEXIMAGE2DPROC,      "glTexImage2D");
    LOAD_GL11(p_glTexParameteri,   PFNGLTEXPARAMETERIPROC,   "glTexParameteri");
    LOAD_GL11(p_glTexSubImage2D,   PFNGLTEXSUBIMAGE2DPROC,   "glTexSubImage2D");
    LOAD_GL11(p_glVertex2f,        PFNGLVERTEX2FPROC,        "glVertex2f");
    LOAD_GL11(p_glViewport,        PFNGLVIEWPORTPROC,        "glViewport");

#undef LOAD_GL11

    g_opengl32Loaded = true;
    return true;
}

static void* GetAnyGLFunc(const char* name) {
    void* p = p_wglGetProcAddress ? reinterpret_cast<void*>(p_wglGetProcAddress(name)) : nullptr;
    if (p == nullptr || p == reinterpret_cast<void*>(1) ||
        p == reinterpret_cast<void*>(2) || p == reinterpret_cast<void*>(3) ||
        p == reinterpret_cast<void*>(-1)) {
        HMODULE mod = g_opengl32Dll ? g_opengl32Dll : GetModuleHandleA("opengl32.dll");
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
