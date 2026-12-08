#include "gl_renderer.h"
#include "gl_loader.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace W2Render {

namespace {

const char* kTexVertSrc = R"(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
uniform vec2 uViewport;
out vec2 vUV;
void main() {
    vec2 ndc = (aPos / uViewport) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vUV = aUV;
}
)";

const char* kTexFragSrc = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uTex;
uniform float uAlpha;
uniform float uFadeBlack;
uniform float uFlashWhite;
uniform int uOpaque;
uniform int uFilterMode; // 0 = direct, 1 = alpha-safe 5-tap bicubic, 2 = nearest snap, 3 = opaque 5-tap bicubic
uniform vec2 uTexSize;
uniform vec2 uMaxTexel;
out vec4 FragColor;

vec2 clampSampleUV(vec2 uv) {
    if (uMaxTexel.x >= 0.0) {
        vec2 minUv = vec2(0.5) / uTexSize;
        vec2 maxUv = (uMaxTexel + 0.5) / uTexSize;
        return clamp(uv, minUv, maxUv);
    }
    return uv;
}

vec4 sampleBicubic5TapOpaque(vec2 uv) {
    vec2 invTexSize = 1.0 / uTexSize;
    vec2 samplePos = uv * uTexSize;
    vec2 texPos1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - texPos1;

    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);

    vec2 w12 = w1 + w2;
    vec2 offset12 = w2 / w12;

    vec2 texPos0  = (texPos1 - 1.0) * invTexSize;
    vec2 texPos3  = (texPos1 + 2.0) * invTexSize;
    vec2 texPos12 = (texPos1 + offset12) * invTexSize;

    float wtm = w12.x * w0.y;
    float wml = w0.x * w12.y;
    float wmm = w12.x * w12.y;
    float wmr = w3.x * w12.y;
    float wbm = w12.x * w3.y;

    vec3 result = vec3(0.0);
    result += texture(uTex, clampSampleUV(vec2(texPos12.x, texPos0.y))).rgb * wtm;
    result += texture(uTex, clampSampleUV(vec2(texPos0.x,  texPos12.y))).rgb * wml;
    result += texture(uTex, clampSampleUV(vec2(texPos12.x, texPos12.y))).rgb * wmm;
    result += texture(uTex, clampSampleUV(vec2(texPos3.x,  texPos12.y))).rgb * wmr;
    result += texture(uTex, clampSampleUV(vec2(texPos12.x, texPos3.y))).rgb * wbm;

    vec3 rgb = clamp(result / (wtm + wml + wmm + wmr + wbm), 0.0, 1.0);
    return vec4(rgb, 1.0);
}

vec4 sampleBicubic5TapAlpha(vec2 uv) {
    vec2 invTexSize = 1.0 / uTexSize;
    vec2 samplePos = uv * uTexSize;
    vec2 texPos1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - texPos1;

    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);

    vec2 w12 = w1 + w2;
    vec2 offset12 = w2 / w12;

    vec2 texPos0  = (texPos1 - 1.0) * invTexSize;
    vec2 texPos3  = (texPos1 + 2.0) * invTexSize;
    vec2 texPos12 = (texPos1 + offset12) * invTexSize;

    float wtm = w12.x * w0.y;
    float wml = w0.x * w12.y;
    float wmm = w12.x * w12.y;
    float wmr = w3.x * w12.y;
    float wbm = w12.x * w3.y;

    vec4 ttm = texture(uTex, clampSampleUV(vec2(texPos12.x, texPos0.y)));
    vec4 tml = texture(uTex, clampSampleUV(vec2(texPos0.x,  texPos12.y)));
    vec4 tmm = texture(uTex, clampSampleUV(vec2(texPos12.x, texPos12.y)));
    vec4 tmr = texture(uTex, clampSampleUV(vec2(texPos3.x,  texPos12.y)));
    vec4 tbm = texture(uTex, clampSampleUV(vec2(texPos12.x, texPos3.y)));

    float aOut = texture(uTex, clampSampleUV(uv)).a;
    if (aOut < 0.004 || tmm.a < 0.004) {
        return vec4(0.0);
    }

    vec3 cmm = tmm.rgb / tmm.a;
    vec3 ctm = (ttm.a > 0.004) ? (ttm.rgb / ttm.a) : cmm;
    vec3 cml = (tml.a > 0.004) ? (tml.rgb / tml.a) : cmm;
    vec3 cmr = (tmr.a > 0.004) ? (tmr.rgb / tmr.a) : cmm;
    vec3 cbm = (tbm.a > 0.004) ? (tbm.rgb / tbm.a) : cmm;

    float etm = wtm * ttm.a;
    float eml = wml * tml.a;
    float emr = wmr * tmr.a;
    float ebm = wbm * tbm.a;

    vec3 rgb = (cmm * wmm + ctm * etm + cml * eml + cmr * emr + cbm * ebm) / (wmm + etm + eml + emr + ebm);
    return vec4(clamp(rgb, 0.0, 1.0), aOut);
}

void main() {
    vec4 col;
    if (uFilterMode == 3) {
        col = sampleBicubic5TapOpaque(vUV);
    } else if (uFilterMode == 2) {
        ivec2 iMax = (uMaxTexel.x >= 0.0) ? ivec2(uMaxTexel) : (ivec2(uTexSize) - ivec2(1));
        ivec2 tc = clamp(ivec2(floor(vUV * uTexSize)), ivec2(0), max(iMax, ivec2(0)));
        col = texelFetch(uTex, tc, 0);
    } else if (uFilterMode == 1) {
        col = (uOpaque != 0) ? sampleBicubic5TapOpaque(vUV) : sampleBicubic5TapAlpha(vUV);
    } else {
        vec2 uv = vUV;
        if (uMaxTexel.x >= 0.0) {
            vec2 maxUv = (uMaxTexel + 0.5) / uTexSize;
            uv = clamp(uv, vec2(0.0), maxUv);
        }
        col = texture(uTex, uv);
    }
    if (uOpaque != 0) {
        col.a = 1.0;
    } else if (col.a < 0.004) {
        discard;
    }
    if (uFlashWhite > 0.0) {
        col.rgb = mix(col.rgb, vec3(1.0), uFlashWhite);
    }
    if (uFadeBlack > 0.0) {
        col.rgb = mix(col.rgb, vec3(0.0), uFadeBlack);
    }
    FragColor = vec4(col.rgb, col.a * uAlpha);
}
)";

const char* kSolidVertSrc = R"(
#version 330 core
layout(location = 0) in vec2 aPos;
uniform vec2 uViewport;
void main() {
    vec2 ndc = (aPos / uViewport) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)";

const char* kSolidFragSrc = R"(
#version 330 core
uniform vec4 uColor;
uniform float uFadeBlack;
uniform float uFlashWhite;
out vec4 FragColor;
void main() {
    vec3 rgb = uColor.rgb;
    if (uFlashWhite > 0.0) {
        rgb = mix(rgb, vec3(1.0), uFlashWhite);
    }
    if (uFadeBlack > 0.0) {
        rgb = mix(rgb, vec3(0.0), uFadeBlack);
    }
    FragColor = vec4(rgb, uColor.a);
}
)";

// OpenGL 2.0 / GLSL 1.20 shaders (Windows XP / DX9-class GPUs & VMs)
const char* kTexVertSrc20 = R"(
#version 120
attribute vec2 aPos;
attribute vec2 aUV;
uniform vec2 uViewport;
varying vec2 vUV;
void main() {
    vec2 ndc = (aPos / uViewport) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vUV = aUV;
}
)";

const char* kTexFragSrc20 = R"(
#version 120
varying vec2 vUV;
uniform sampler2D uTex;
uniform float uAlpha;
uniform float uFadeBlack;
uniform float uFlashWhite;
uniform int uOpaque;
uniform int uFilterMode;
uniform vec2 uTexSize;
uniform vec2 uMaxTexel;

vec2 clampSampleUV20(vec2 uv) {
    if (uMaxTexel.x >= 0.0) {
        vec2 minUv = vec2(0.5) / uTexSize;
        vec2 maxUv = (uMaxTexel + 0.5) / uTexSize;
        return clamp(uv, minUv, maxUv);
    }
    return uv;
}

vec4 sampleBicubic5TapOpaque20(vec2 uv) {
    vec2 invTexSize = 1.0 / uTexSize;
    vec2 samplePos = uv * uTexSize;
    vec2 texPos1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - texPos1;

    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);

    vec2 w12 = w1 + w2;
    vec2 offset12 = w2 / w12;

    vec2 texPos0  = (texPos1 - 1.0) * invTexSize;
    vec2 texPos3  = (texPos1 + 2.0) * invTexSize;
    vec2 texPos12 = (texPos1 + offset12) * invTexSize;

    float wtm = w12.x * w0.y;
    float wml = w0.x * w12.y;
    float wmm = w12.x * w12.y;
    float wmr = w3.x * w12.y;
    float wbm = w12.x * w3.y;

    vec3 result = vec3(0.0);
    result += texture2D(uTex, clampSampleUV20(vec2(texPos12.x, texPos0.y))).rgb * wtm;
    result += texture2D(uTex, clampSampleUV20(vec2(texPos0.x,  texPos12.y))).rgb * wml;
    result += texture2D(uTex, clampSampleUV20(vec2(texPos12.x, texPos12.y))).rgb * wmm;
    result += texture2D(uTex, clampSampleUV20(vec2(texPos3.x,  texPos12.y))).rgb * wmr;
    result += texture2D(uTex, clampSampleUV20(vec2(texPos12.x, texPos3.y))).rgb * wbm;

    vec3 rgb = clamp(result / (wtm + wml + wmm + wmr + wbm), 0.0, 1.0);
    return vec4(rgb, 1.0);
}

vec4 sampleBicubic5TapAlpha20(vec2 uv) {
    vec2 invTexSize = 1.0 / uTexSize;
    vec2 samplePos = uv * uTexSize;
    vec2 texPos1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - texPos1;

    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);

    vec2 w12 = w1 + w2;
    vec2 offset12 = w2 / w12;

    vec2 texPos0  = (texPos1 - 1.0) * invTexSize;
    vec2 texPos3  = (texPos1 + 2.0) * invTexSize;
    vec2 texPos12 = (texPos1 + offset12) * invTexSize;

    float wtm = w12.x * w0.y;
    float wml = w0.x * w12.y;
    float wmm = w12.x * w12.y;
    float wmr = w3.x * w12.y;
    float wbm = w12.x * w3.y;

    vec4 ttm = texture2D(uTex, clampSampleUV20(vec2(texPos12.x, texPos0.y)));
    vec4 tml = texture2D(uTex, clampSampleUV20(vec2(texPos0.x,  texPos12.y)));
    vec4 tmm = texture2D(uTex, clampSampleUV20(vec2(texPos12.x, texPos12.y)));
    vec4 tmr = texture2D(uTex, clampSampleUV20(vec2(texPos3.x,  texPos12.y)));
    vec4 tbm = texture2D(uTex, clampSampleUV20(vec2(texPos12.x, texPos3.y)));

    float aOut = texture2D(uTex, clampSampleUV20(uv)).a;
    if (aOut < 0.004 || tmm.a < 0.004) {
        return vec4(0.0);
    }

    vec3 cmm = tmm.rgb / tmm.a;
    vec3 ctm = (ttm.a > 0.004) ? (ttm.rgb / ttm.a) : cmm;
    vec3 cml = (tml.a > 0.004) ? (tml.rgb / tml.a) : cmm;
    vec3 cmr = (tmr.a > 0.004) ? (tmr.rgb / tmr.a) : cmm;
    vec3 cbm = (tbm.a > 0.004) ? (tbm.rgb / tbm.a) : cmm;

    float etm = wtm * ttm.a;
    float eml = wml * tml.a;
    float emr = wmr * tmr.a;
    float ebm = wbm * tbm.a;

    vec3 rgb = (cmm * wmm + ctm * etm + cml * eml + cmr * emr + cbm * ebm) / (wmm + etm + eml + emr + ebm);
    return vec4(clamp(rgb, 0.0, 1.0), aOut);
}

void main() {
    vec4 col;
    if (uFilterMode == 3) {
        col = sampleBicubic5TapOpaque20(vUV);
    } else if (uFilterMode == 2) {
        vec2 maxT = (uMaxTexel.x >= 0.0) ? uMaxTexel : (uTexSize - vec2(1.0));
        vec2 tc = clamp(floor(vUV * uTexSize), vec2(0.0), max(maxT, vec2(0.0)));
        col = texture2D(uTex, (tc + 0.5) / uTexSize);
    } else if (uFilterMode == 1) {
        col = (uOpaque != 0) ? sampleBicubic5TapOpaque20(vUV) : sampleBicubic5TapAlpha20(vUV);
    } else {
        vec2 uv = vUV;
        if (uMaxTexel.x >= 0.0) {
            vec2 maxUv = (uMaxTexel + 0.5) / uTexSize;
            uv = clamp(uv, vec2(0.0), maxUv);
        }
        col = texture2D(uTex, uv);
    }
    if (uOpaque != 0) {
        col.a = 1.0;
    } else if (col.a < 0.004) {
        discard;
    }
    if (uFlashWhite > 0.0) {
        col.rgb = mix(col.rgb, vec3(1.0), uFlashWhite);
    }
    if (uFadeBlack > 0.0) {
        col.rgb = mix(col.rgb, vec3(0.0), uFadeBlack);
    }
    gl_FragColor = vec4(col.rgb, col.a * uAlpha);
}
)";

const char* kSolidVertSrc20 = R"(
#version 120
attribute vec2 aPos;
uniform vec2 uViewport;
void main() {
    vec2 ndc = (aPos / uViewport) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)";

const char* kSolidFragSrc20 = R"(
#version 120
uniform vec4 uColor;
uniform float uFadeBlack;
uniform float uFlashWhite;
void main() {
    vec3 rgb = uColor.rgb;
    if (uFlashWhite > 0.0) {
        rgb = mix(rgb, vec3(1.0), uFlashWhite);
    }
    if (uFadeBlack > 0.0) {
        rgb = mix(rgb, vec3(0.0), uFadeBlack);
    }
    gl_FragColor = vec4(rgb, uColor.a);
}
)";

int NextPow2Int(int v) {
    int p = 1;
    while (p < v && p < 16384) p <<= 1;
    return p;
}

void ParseGLVersion(const char* versionStr, int& major, int& minor) {
    major = 1;
    minor = 1;
    if (!versionStr) return;
    int ma = 0, mi = 0;
    if (sscanf(versionStr, "%d.%d", &ma, &mi) >= 2 && ma >= 1) {
        major = ma;
        minor = mi;
    }
}

bool HasGLExtension(const char* extList, const char* name) {
    if (!extList || !name) return false;
    size_t len = std::strlen(name);
    const char* p = extList;
    while ((p = std::strstr(p, name)) != nullptr) {
        bool startOk = (p == extList || p[-1] == ' ');
        bool endOk = (p[len] == '\0' || p[len] == ' ');
        if (startOk && endOk) return true;
        p += len;
    }
    return false;
}

GLuint CompileShader(GLenum type, const char* src) {
    GLuint s = GL::CreateShader(type);
    GL::ShaderSource(s, 1, &src, nullptr);
    GL::CompileShader(s);
    GLint ok = 0;
    GL::GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[1024] = {};
        GL::GetShaderInfoLog(s, sizeof(logBuf), nullptr, logBuf);
        Log("Shader compile error: %s", logBuf);
        GL::DeleteShader(s);
        return 0;
    }
    return s;
}

GLuint LinkProgram(const char* vsSrc, const char* fsSrc, bool bindLegacyAttribs, bool hasUV) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc);
    if (!vs) return 0;
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc);
    if (!fs) {
        GL::DeleteShader(vs);
        return 0;
    }
    GLuint prog = GL::CreateProgram();
    GL::AttachShader(prog, vs);
    GL::AttachShader(prog, fs);
    if (bindLegacyAttribs && GL::BindAttribLocation) {
        GL::BindAttribLocation(prog, 0, "aPos");
        if (hasUV) GL::BindAttribLocation(prog, 1, "aUV");
    }
    GL::LinkProgram(prog);
    GL::DeleteShader(vs);
    GL::DeleteShader(fs);

    GLint ok = 0;
    GL::GetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char logBuf[1024] = {};
        GL::GetProgramInfoLog(prog, sizeof(logBuf), nullptr, logBuf);
        Log("Program link error: %s", logBuf);
        GL::DeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool BootstrapWgl() {
    WNDCLASSA wc = {};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "W2RenderDummyGL";
    RegisterClassA(&wc);

    HWND dummy = CreateWindowA(wc.lpszClassName, "", WS_OVERLAPPED,
                               0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummy) return false;

    HDC dc = GetDC(dummy);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;

    int pf = ChoosePixelFormat(dc, &pfd);
    bool ok = false;
    if (pf && SetPixelFormat(dc, pf, &pfd)) {
        HGLRC rc = wglCreateContext(dc);
        if (rc) {
            if (wglMakeCurrent(dc, rc)) {
                ok = GL::LoadWglExtensions();
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(rc);
        }
    }
    ReleaseDC(dummy, dc);
    DestroyWindow(dummy);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    return ok;
}

constexpr int kDebrisSpriteId = 6;
constexpr float kLargeDebrisFadePx = 96.0f;

bool IsLargeDebrisSprite(const TrueColorSprite& spr) {
    if (spr.baseWidth > 64 || spr.baseHeight > 64) return true;
    for (const SpriteFrame& fr : spr.frames) {
        if (fr.width > 28 || fr.height > 28) return true;
    }
    return false;
}

} // namespace

GLRenderer& GLRenderer::Instance() {
    static GLRenderer inst;
    return inst;
}

const char* GLRenderer::GetActiveBackendName() const {
    switch (backend_) {
        case GLBackend::GL33: return "OpenGL 3.3 Core";
        case GLBackend::GL20: return "OpenGL 2.0 Shaders";
        case GLBackend::GL11: return "OpenGL 1.1 Fixed-Function";
        default:              return "None";
    }
}

int GLRenderer::AlignTexDim(int dim) const {
    if (dim <= 0) return 1;
    return supportsNPOT_ ? dim : NextPow2Int(dim);
}

bool GLRenderer::Initialize(HWND hwnd, int renderWidth, int renderHeight) {
    if (initialized_) return true;
    ResetFramePresentation();

    hwnd_ = hwnd;
    renderW_ = std::max(renderWidth, 160);
    renderH_ = std::max(renderHeight, 100);
    aspectW_ = renderW_;
    aspectH_ = renderH_;
    focusX_ = renderW_ / 2;
    focusY_ = renderH_ / 2;
    clipX0_ = 0;
    clipY0_ = 0;
    clipX1_ = renderW_;
    clipY1_ = renderH_;
    uiMode_ = false;
    uiScaleX_ = 1.0f;
    uiScaleY_ = 1.0f;

    std::memset(basePalette_, 0, sizeof(basePalette_));
    std::memset(paletteGroup_, 1, sizeof(paletteGroup_));
    fadeBlack_ = 0.0f;
    flashWhite_ = 0.0f;

    activeMode_ = GetConfig().displayMode;
    ApplyWindowStyle(activeMode_);

    if (!CreateGLContext(hwnd_)) {
        Log("ERROR: CreateGLContext failed across OpenGL 3.3, 2.0, and 1.1!");
        return false;
    }

    CreateGeometry();

    RECT rc = {};
    GetClientRect(hwnd_, &rc);
    clientW_ = std::max<int>(1, rc.right - rc.left);
    clientH_ = std::max<int>(1, rc.bottom - rc.top);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    UpdatePresentRect();
    ClearBackbuffer();
    SwapBuffers(hdc_);
    needsFrameClear_ = true;

    initialized_ = true;
    const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    Log("OpenGL renderer ready [%s]: %s | %s | GL=%s | NPOT=%d | Render=%dx%d Client=%dx%d Present=%dx%d",
        GetActiveBackendName(),
        vendor ? vendor : "?",
        renderer ? renderer : "?",
        version ? version : "?",
        supportsNPOT_ ? 1 : 0,
        renderW_, renderH_, clientW_, clientH_, presentW_, presentH_);
    return true;
}

void GLRenderer::Shutdown() {
    if (!initialized_) return;

    quadBatchVerts_.clear();
    quadBatchOpen_ = false;
    quadVboCapacityVerts_ = 0;

    if (hdc_ && hglrc_) {
        wglMakeCurrent(hdc_, hglrc_);

        for (int i = 0; i < 1024; ++i) {
            if (sprites_[i]) {
                sprites_[i]->ReleaseTextures();
                sprites_[i].reset();
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (lands_[i].tex) {
                glDeleteTextures(1, &lands_[i].tex);
                lands_[i] = LandSlot{};
            }
        }
        if (gradTex_) { glDeleteTextures(1, &gradTex_); gradTex_ = 0; }
        if (waterFadeTex_) { glDeleteTextures(1, &waterFadeTex_); waterFadeTex_ = 0; }
        waterFadeCachedColor_ = 0;
        if (dynBmpTex_) { glDeleteTextures(1, &dynBmpTex_); dynBmpTex_ = 0; }
        DestroyWorldFbo();
        if (quadVbo_ && GL::DeleteBuffers) { GL::DeleteBuffers(1, &quadVbo_); quadVbo_ = 0; }
        if (quadVao_ && GL::DeleteVertexArrays) { GL::DeleteVertexArrays(1, &quadVao_); quadVao_ = 0; }
        if (solidVbo_ && GL::DeleteBuffers) { GL::DeleteBuffers(1, &solidVbo_); solidVbo_ = 0; }
        if (solidVao_ && GL::DeleteVertexArrays) { GL::DeleteVertexArrays(1, &solidVao_); solidVao_ = 0; }
        DestroyShaders();
    }

    DestroyGLContext();
    backend_ = GLBackend::None;

    if (displayModeChanged_) {
        ChangeDisplaySettingsA(nullptr, 0);
        displayModeChanged_ = false;
    }

    trueColorBitmaps_.clear();
    cachedGradBmp_ = nullptr;
    gradTopColorIdx_ = -1;
    gradTopTrueColor_ = 0;
    largeDebris_ = false;
    gradDrawnThisFrame_ = false;
    skyUpperDrawnThisFrame_ = false;
    initialized_ = false;
    ResetFramePresentation();
    Log("OpenGL renderer shut down cleanly.");
}

bool GLRenderer::CreateGLContext(HWND hwnd) {
    if (!GL::LoadOpengl32()) {
        return false;
    }

    const GLBackendPref pref = GetConfig().preferredBackend;
    bool hasWglArb = (pref != GLBackendPref::GL11) ? BootstrapWgl() : false;

    hdc_ = GetDC(hwnd);
    if (!hdc_) return false;

    int pixelFormat = 0;
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_SWAP_COPY;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;

    if (hasWglArb && GL::wglChoosePixelFormatARB) {
        // Prefer WGL_SWAP_COPY_ARB so SwapBuffers keeps DWM/screenshot surfaces up-to-date
        const int attribsSwapCopy[] = {
            WGL_DRAW_TO_WINDOW_ARB, GL_TRUE,
            WGL_SUPPORT_OPENGL_ARB, GL_TRUE,
            WGL_DOUBLE_BUFFER_ARB,  GL_TRUE,
            WGL_SWAP_METHOD_ARB,    WGL_SWAP_COPY_ARB,
            WGL_PIXEL_TYPE_ARB,     WGL_TYPE_RGBA_ARB,
            WGL_COLOR_BITS_ARB,     32,
            WGL_ALPHA_BITS_ARB,     8,
            WGL_DEPTH_BITS_ARB,     0,
            WGL_STENCIL_BITS_ARB,   0,
            0
        };
        const int attribsFallback[] = {
            WGL_DRAW_TO_WINDOW_ARB, GL_TRUE,
            WGL_SUPPORT_OPENGL_ARB, GL_TRUE,
            WGL_DOUBLE_BUFFER_ARB,  GL_TRUE,
            WGL_PIXEL_TYPE_ARB,     WGL_TYPE_RGBA_ARB,
            WGL_COLOR_BITS_ARB,     32,
            WGL_ALPHA_BITS_ARB,     8,
            WGL_DEPTH_BITS_ARB,     0,
            WGL_STENCIL_BITS_ARB,   0,
            0
        };
        UINT numFormats = 0;
        if (!GL::wglChoosePixelFormatARB(hdc_, attribsSwapCopy, nullptr, 1, &pixelFormat, &numFormats) || numFormats == 0) {
            if (!GL::wglChoosePixelFormatARB(hdc_, attribsFallback, nullptr, 1, &pixelFormat, &numFormats) || numFormats == 0) {
                pixelFormat = ChoosePixelFormat(hdc_, &pfd);
            }
        }
    } else {
        pixelFormat = ChoosePixelFormat(hdc_, &pfd);
    }

    if (!pixelFormat) return false;
    DescribePixelFormat(hdc_, pixelFormat, sizeof(pfd), &pfd);
    if (!SetPixelFormat(hdc_, pixelFormat, &pfd)) {
        Log("SetPixelFormat failed (err=%lu)", GetLastError());
        return false;
    }

    backend_ = GLBackend::None;

    // Tier 1: Try OpenGL 3.3 Core Profile
    if ((pref == GLBackendPref::Auto || pref == GLBackendPref::GL33) &&
        hasWglArb && GL::wglCreateContextAttribsARB) {
        const int ctxAttribs[] = {
            WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
            WGL_CONTEXT_MINOR_VERSION_ARB, 3,
            WGL_CONTEXT_PROFILE_MASK_ARB,  WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
            0
        };
        HGLRC rc33 = GL::wglCreateContextAttribsARB(hdc_, nullptr, ctxAttribs);
        if (rc33) {
            if (wglMakeCurrent(hdc_, rc33) && GL::LoadGl33Functions() && CreateShaders(GLBackend::GL33)) {
                hglrc_ = rc33;
                backend_ = GLBackend::GL33;
                supportsNPOT_ = true;
                clampWrapMode_ = GL_CLAMP_TO_EDGE;
            } else {
                Log("OpenGL 3.3 Core unavailable or shader init failed; falling back...");
                DestroyShaders();
                wglMakeCurrent(nullptr, nullptr);
                wglDeleteContext(rc33);
            }
        }
    }

    // Tier 2 & 3: Legacy context -> OpenGL 2.0 Shaders or OpenGL 1.1 Fixed-Function
    if (backend_ == GLBackend::None) {
        HGLRC rcLegacy = wglCreateContext(hdc_);
        if (!rcLegacy || !wglMakeCurrent(hdc_, rcLegacy)) {
            Log("wglCreateContext/wglMakeCurrent failed (err=%lu)", GetLastError());
            if (rcLegacy) wglDeleteContext(rcLegacy);
            return false;
        }
        hglrc_ = rcLegacy;

        int glMajor = 1, glMinor = 1;
        ParseGLVersion(reinterpret_cast<const char*>(glGetString(GL_VERSION)), glMajor, glMinor);
        const char* extStr = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));

        supportsNPOT_ = (glMajor >= 2) || HasGLExtension(extStr, "GL_ARB_texture_non_power_of_two");
        bool hasClampToEdge = (glMajor > 1 || glMinor >= 2) ||
                              HasGLExtension(extStr, "GL_EXT_texture_edge_clamp") ||
                              HasGLExtension(extStr, "GL_SGIS_texture_edge_clamp");
        clampWrapMode_ = hasClampToEdge ? GL_CLAMP_TO_EDGE : GL_CLAMP;

        if ((pref == GLBackendPref::Auto || pref == GLBackendPref::GL20) && glMajor >= 2) {
            if (GL::LoadGl20Functions() && CreateShaders(GLBackend::GL20)) {
                backend_ = GLBackend::GL20;
            } else {
                Log("OpenGL 2.0 shader init failed; falling back to OpenGL 1.1 fixed-function...");
                DestroyShaders();
            }
        }

        if (backend_ == GLBackend::None) {
            GL::LoadOptionalSwapInterval();
            backend_ = GLBackend::GL11;
            if (pref == GLBackendPref::GL11) {
                // Exercise power-of-two texture padding when explicitly testing GL 1.1
                supportsNPOT_ = false;
            }
        }
    }

    if (GL::wglSwapIntervalEXT) {
        GL::wglSwapIntervalEXT(GetConfig().vsync ? 1 : 0);
    }

    return true;
}

void GLRenderer::DestroyGLContext() {
    if (hglrc_) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(hglrc_);
        hglrc_ = nullptr;
    }
    if (hdc_ && hwnd_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }
}

void GLRenderer::DestroyShaders() {
    if (texProg_ && GL::DeleteProgram) { GL::DeleteProgram(texProg_); texProg_ = 0; }
    if (solidProg_ && GL::DeleteProgram) { GL::DeleteProgram(solidProg_); solidProg_ = 0; }
}

bool GLRenderer::CreateShaders(GLBackend targetBackend) {
    bool legacy = (targetBackend == GLBackend::GL20);
    const char* tv = legacy ? kTexVertSrc20 : kTexVertSrc;
    const char* tf = legacy ? kTexFragSrc20 : kTexFragSrc;
    const char* sv = legacy ? kSolidVertSrc20 : kSolidVertSrc;
    const char* sf = legacy ? kSolidFragSrc20 : kSolidFragSrc;

    texProg_ = LinkProgram(tv, tf, legacy, true);
    if (!texProg_) return false;
    texLocViewport_   = GL::GetUniformLocation(texProg_, "uViewport");
    texLocSampler_    = GL::GetUniformLocation(texProg_, "uTex");
    texLocAlpha_      = GL::GetUniformLocation(texProg_, "uAlpha");
    texLocFadeBlack_  = GL::GetUniformLocation(texProg_, "uFadeBlack");
    texLocFlashWhite_ = GL::GetUniformLocation(texProg_, "uFlashWhite");
    texLocOpaque_     = GL::GetUniformLocation(texProg_, "uOpaque");
    texLocFilterMode_ = GL::GetUniformLocation(texProg_, "uFilterMode");
    texLocTexSize_    = GL::GetUniformLocation(texProg_, "uTexSize");
    texLocMaxTexel_   = GL::GetUniformLocation(texProg_, "uMaxTexel");

    solidProg_ = LinkProgram(sv, sf, legacy, false);
    if (!solidProg_) {
        DestroyShaders();
        return false;
    }
    solidLocViewport_   = GL::GetUniformLocation(solidProg_, "uViewport");
    solidLocColor_      = GL::GetUniformLocation(solidProg_, "uColor");
    solidLocFadeBlack_  = GL::GetUniformLocation(solidProg_, "uFadeBlack");
    solidLocFlashWhite_ = GL::GetUniformLocation(solidProg_, "uFlashWhite");

    return true;
}

void GLRenderer::CreateGeometry() {
    if (backend_ == GLBackend::GL11) {
        return;
    }

    quadVboCapacityVerts_ = 1024 * 6;
    if (backend_ == GLBackend::GL33) {
        GL::GenVertexArrays(1, &quadVao_);
        GL::GenBuffers(1, &quadVbo_);
        GL::BindVertexArray(quadVao_);
        GL::BindBuffer(GL_ARRAY_BUFFER, quadVbo_);
        GL::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quadVboCapacityVerts_ * sizeof(float) * 4), nullptr, GL_STREAM_DRAW);
        GL::EnableVertexAttribArray(0);
        GL::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(0));
        GL::EnableVertexAttribArray(1);
        GL::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(sizeof(float) * 2));

        GL::GenVertexArrays(1, &solidVao_);
        GL::GenBuffers(1, &solidVbo_);
        GL::BindVertexArray(solidVao_);
        GL::BindBuffer(GL_ARRAY_BUFFER, solidVbo_);
        solidVboCapacity_ = 128;
        GL::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidVboCapacity_ * sizeof(float) * 2), nullptr, GL_STREAM_DRAW);
        GL::EnableVertexAttribArray(0);
        GL::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 2, reinterpret_cast<void*>(0));

        GL::BindVertexArray(0);
        GL::BindBuffer(GL_ARRAY_BUFFER, 0);
    } else if (backend_ == GLBackend::GL20) {
        GL::GenBuffers(1, &quadVbo_);
        GL::BindBuffer(GL_ARRAY_BUFFER, quadVbo_);
        GL::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quadVboCapacityVerts_ * sizeof(float) * 4), nullptr, GL_STREAM_DRAW);

        GL::GenBuffers(1, &solidVbo_);
        GL::BindBuffer(GL_ARRAY_BUFFER, solidVbo_);
        solidVboCapacity_ = 128;
        GL::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidVboCapacity_ * sizeof(float) * 2), nullptr, GL_STREAM_DRAW);

        GL::BindBuffer(GL_ARRAY_BUFFER, 0);
    }
}

void GLRenderer::ApplyWindowStyle(DisplayMode mode) {
    if (!hwnd_) return;

    // Restore desktop mode if leaving exclusive fullscreen
    if (displayModeChanged_ && mode != DisplayMode::Fullscreen) {
        ChangeDisplaySettingsA(nullptr, 0);
        displayModeChanged_ = false;
    }

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);

    if (mode == DisplayMode::Fullscreen) {
        DEVMODEA dm = {};
        dm.dmSize = sizeof(dm);
        dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        dm.dmPelsWidth = static_cast<DWORD>(renderW_);
        dm.dmPelsHeight = static_cast<DWORD>(renderH_);
        dm.dmBitsPerPel = 32;
        if (ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL) {
            displayModeChanged_ = true;
            screenW = renderW_;
            screenH = renderH_;
            Log("Entered exclusive fullscreen %dx%d@32bpp", renderW_, renderH_);
        } else {
            Log("Exclusive fullscreen %dx%d not supported by monitor; falling back to borderless fullscreen.", renderW_, renderH_);
            mode = DisplayMode::Borderless;
        }
    }

    activeMode_ = mode;

    if (mode == DisplayMode::Windowed) {
        DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
        DWORD exStyle = WS_EX_APPWINDOW;
        SetWindowLongA(hwnd_, GWL_STYLE, static_cast<LONG>(style));
        SetWindowLongA(hwnd_, GWL_EXSTYLE, static_cast<LONG>(exStyle));
        SetWindowTextA(hwnd_, "Worms 2");

        int winX = 0, winY = 0, winW = 0, winH = 0;
        if (hasSavedWindowRect_) {
            winX = savedWindowRect_.left;
            winY = savedWindowRect_.top;
            winW = savedWindowRect_.right - savedWindowRect_.left;
            winH = savedWindowRect_.bottom - savedWindowRect_.top;
        } else {
            int cw = renderW_;
            int ch = renderH_;

            // Keep initial windowed client comfortably inside desktop work area if auto-sized
            RECT work = {};
            SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
            int maxW = (work.right - work.left) - 40;
            int maxH = (work.bottom - work.top) - 60;
            if (cw > maxW || ch > maxH) {
                double scale = std::min(static_cast<double>(maxW) / cw, static_cast<double>(maxH) / ch);
                cw = std::max(320, static_cast<int>(cw * scale));
                ch = std::max(200, static_cast<int>(ch * scale));
            }

            RECT adj = { 0, 0, cw, ch };
            AdjustWindowRectEx(&adj, style, FALSE, exStyle);
            winW = adj.right - adj.left;
            winH = adj.bottom - adj.top;

            winX = work.left + ((work.right - work.left) - winW) / 2;
            winY = work.top + ((work.bottom - work.top) - winH) / 2;
        }

        SetWindowPos(hwnd_, HWND_NOTOPMOST, winX, winY, winW, winH,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        // Borderless or Fullscreen popup
        DWORD style = WS_POPUP | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
        DWORD exStyle = WS_EX_APPWINDOW;
        SetWindowLongA(hwnd_, GWL_STYLE, static_cast<LONG>(style));
        SetWindowLongA(hwnd_, GWL_EXSTYLE, static_cast<LONG>(exStyle));
        SetWindowPos(hwnd_, HWND_TOP, 0, 0, screenW, screenH,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }

    RECT rc = {};
    GetClientRect(hwnd_, &rc);
    clientW_ = std::max<int>(1, rc.right - rc.left);
    clientH_ = std::max<int>(1, rc.bottom - rc.top);
}

void GLRenderer::ToggleWindowedBorderless() {
    if (!initialized_ || !hwnd_) return;
    if (activeMode_ == DisplayMode::Windowed) {
        GetWindowRect(hwnd_, &savedWindowRect_);
        hasSavedWindowRect_ = true;
        ApplyWindowStyle(DisplayMode::Borderless);
    } else {
        ApplyWindowStyle(DisplayMode::Windowed);
    }
    UpdatePresentRect();
    ClearBackbuffer();
    Log("Toggled display mode -> %s (Client=%dx%d Present=%dx%d)",
        activeMode_ == DisplayMode::Windowed ? "windowed" : "borderless",
        clientW_, clientH_, presentW_, presentH_);
}

void GLRenderer::SetBaseAspectResolution(int width, int height) {
    aspectW_ = std::max(width, 160);
    aspectH_ = std::max(height, 100);
    if (initialized_) {
        UpdatePresentRect();
        ClearBackbuffer();
    }
}

void GLRenderer::SetLogicalResolution(int width, int height) {
    renderW_ = std::max(width, 160);
    renderH_ = std::max(height, 100);
    if (aspectW_ <= 0 || aspectH_ <= 0) {
        aspectW_ = renderW_;
        aspectH_ = renderH_;
    }
}

int GLRenderer::GetWorldPresentHeight() const {
    if (!waterClamped_ || presentW_ <= 0 || presentH_ <= 0 || renderW_ <= 0 || renderH_ <= 0) {
        return presentH_;
    }
    double scaleX = static_cast<double>(presentW_) / static_cast<double>(renderW_);
    int h = static_cast<int>(std::lround(static_cast<double>(renderH_) * scaleX));
    return std::clamp(h, 1, presentH_);
}

float GLRenderer::ComputeUIFocusY() const {
    if (renderH_ <= 0) return 0.0f;
    int wph = GetWorldPresentHeight();
    if (wph < presentH_) {
        float topPhys = static_cast<float>(worldTopClipPhys_);
        float logicalSpan = static_cast<float>(std::max(1, renderH_ - worldTopClipLogical_));
        float t = (static_cast<float>(focusY_) - static_cast<float>(worldTopClipLogical_)) / logicalSpan;
        return topPhys + t * (static_cast<float>(presentH_) - topPhys);
    }
    return static_cast<float>(focusY_) * (static_cast<float>(presentH_) / static_cast<float>(renderH_));
}

void GLRenderer::EnsureWaterExtensionDrawn() {
    if (IsFrameSuspended()) return;
    if (waterExtensionDrawn_ || !initialized_ || !hdc_ || !hglrc_) return;
    int wph = GetWorldPresentHeight();
    if (wph >= presentH_ || waterFillColorIdx_ < 0 || presentW_ <= 0) return;
    waterExtensionDrawn_ = true;

    EnsureGLContextCurrent();

    // 1. Soft underwater depth-fade strip right above wph so sinking objects dissolve smoothly
    int colorIdx = waterFillColorIdx_ & 0xFF;
    uint32_t waterRgb = basePalette_[colorIdx] & 0x00FFFFFFu;
    if (wph > worldTopClipPhys_ && renderW_ > 0) {
        constexpr int kFadeTexH = 64;
        if (!waterFadeTex_ || waterFadeCachedColor_ != waterRgb) {
            FlushQuadBatch();
            uint32_t pixels[kFadeTexH];
            for (int i = 0; i < kFadeTexH; ++i) {
                float t = static_cast<float>(i) / static_cast<float>(kFadeTexH - 1);
                float smooth = t * t * (3.0f - 2.0f * t);
                uint32_t a = static_cast<uint32_t>(std::lround(smooth * 255.0f));
                pixels[i] = (a << 24) | waterRgb;
            }
            if (!waterFadeTex_) glGenTextures(1, &waterFadeTex_);
            glBindTexture(GL_TEXTURE_2D, waterFadeTex_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrapMode_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, kFadeTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glBindTexture(GL_TEXTURE_2D, 0);
            waterFadeCachedColor_ = waterRgb;
        }
        if (waterFadeTex_) {
            double scaleX = static_cast<double>(presentW_) / static_cast<double>(renderW_);
            int fadeH = std::max(1, static_cast<int>(std::lround(96.0 * scaleX)));
            int fadeTop = std::max(worldTopClipPhys_, wph - fadeH);
            if (fadeTop < wph) {
                ApplyPhysicalScissor(0, fadeTop, presentW_, wph);
                float v0 = 0.5f / static_cast<float>(kFadeTexH);
                float v1 = (static_cast<float>(kFadeTexH) - 0.5f) / static_cast<float>(kFadeTexH);
                DrawTexturedQuad(waterFadeTex_,
                                 0.0f, static_cast<float>(fadeTop),
                                 static_cast<float>(presentW_), static_cast<float>(wph),
                                 0.5f, v0, 0.5f, v1,
                                 paletteGroup_[colorIdx], 1.0f, false,
                                 0, 1.0f, static_cast<float>(kFadeTexH),
                                 true, true, 0.0f, 0.0f);
            }
        }
    }

    // 2. Solid water fill across the unused bottom band below wph
    int fillTop = std::max(wph, worldTopClipPhys_);
    if (fillTop >= presentH_) return;

    ApplyPhysicalScissor(0, fillTop, presentW_, presentH_);
    const float verts[12] = {
        0.0f, static_cast<float>(fillTop),
        static_cast<float>(presentW_), static_cast<float>(fillTop),
        static_cast<float>(presentW_), static_cast<float>(presentH_),
        0.0f, static_cast<float>(fillTop),
        static_cast<float>(presentW_), static_cast<float>(presentH_),
        0.0f, static_cast<float>(presentH_),
    };
    DrawSolidTriangles(verts, 6, waterFillColorIdx_, true, true);
}

void GLRenderer::EnsureGLContextCurrent() const {
    if (hdc_ && hglrc_ && wglGetCurrentContext() != hglrc_) {
        wglMakeCurrent(hdc_, hglrc_);
    }
}

void GLRenderer::SetUIMode(bool enabled, float uiScaleX, float uiScaleY) {
    if (enabled != uiMode_) {
        FlushQuadBatch();
    }
    if (enabled && !IsFrameSuspended()) {
        if (worldFboActive_) {
            FlushWorldFbo();
        }
        EnsureWaterExtensionDrawn();
    }
    uiMode_ = enabled;
    uiScaleX_ = (uiScaleX > 0.05f) ? uiScaleX : 1.0f;
    uiScaleY_ = (uiScaleY > 0.05f) ? uiScaleY : 1.0f;
}

void GLRenderer::OnWindowResized(int clientWidth, int clientHeight) {
    if (clientWidth <= 0 || clientHeight <= 0) return;
    clientW_ = clientWidth;
    clientH_ = clientHeight;
    if (initialized_) {
        UpdatePresentRect();
        ClearBackbuffer();
    }
}

void GLRenderer::UpdatePresentRect() {
    if (clientW_ <= 0 || clientH_ <= 0) return;
    int refW = (aspectW_ > 0) ? aspectW_ : renderW_;
    int refH = (aspectH_ > 0) ? aspectH_ : renderH_;
    if (refW <= 0 || refH <= 0) return;

    double srcAspect = static_cast<double>(refW) / static_cast<double>(refH);
    double dstAspect = static_cast<double>(clientW_) / static_cast<double>(clientH_);
    if (dstAspect > srcAspect) {
        presentH_ = clientH_;
        presentW_ = std::max(1, static_cast<int>(std::lround(clientH_ * srcAspect)));
        presentX_ = (clientW_ - presentW_) / 2;
        presentY_ = 0;
    } else {
        presentW_ = clientW_;
        presentH_ = std::max(1, static_cast<int>(std::lround(clientW_ / srcAspect)));
        presentX_ = 0;
        presentY_ = (clientH_ - presentH_) / 2;
    }
}

bool GLRenderer::ShouldUseWorldFbo() const {
    return GetConfig().textureFilter == TextureFilter::Bicubic &&
           backend_ != GLBackend::GL11 &&
           supportsNPOT_ &&
           GL::HasFboSupport() &&
           renderW_ > 0 && renderH_ > 0 &&
           presentW_ > 0 && presentH_ > 0 &&
           (renderW_ != presentW_ || renderH_ != GetWorldPresentHeight());
}

bool GLRenderer::EnsureWorldFbo() {
    if (!GL::HasFboSupport() || renderW_ <= 0 || renderH_ <= 0) return false;
    if (worldFbo_ && worldTex_ && worldFboW_ == renderW_ && worldFboH_ == renderH_) {
        return true;
    }

    if (!worldTex_) {
        glGenTextures(1, &worldTex_);
    }
    glBindTexture(GL_TEXTURE_2D, worldTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrapMode_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, renderW_, renderH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);

    if (!worldFbo_) {
        GL::GenFramebuffers(1, &worldFbo_);
    }
    GL::BindFramebuffer(GL_FRAMEBUFFER, worldFbo_);
    GL::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, worldTex_, 0);
    GLenum status = GL::CheckFramebufferStatus(GL_FRAMEBUFFER);
    GL::BindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Log("World FBO incomplete (status=0x%X); using direct rendering.", status);
        DestroyWorldFbo();
        return false;
    }

    worldFboW_ = renderW_;
    worldFboH_ = renderH_;
    return true;
}

void GLRenderer::DestroyWorldFbo() {
    if (worldFbo_ && GL::BindFramebuffer && GL::DeleteFramebuffers) {
        GL::BindFramebuffer(GL_FRAMEBUFFER, 0);
        GL::DeleteFramebuffers(1, &worldFbo_);
        worldFbo_ = 0;
    }
    if (worldTex_) {
        glDeleteTextures(1, &worldTex_);
        worldTex_ = 0;
    }
    worldFboW_ = 0;
    worldFboH_ = 0;
    worldFboActive_ = false;
    worldFboFlushed_ = false;
}

void GLRenderer::BeginWorldFbo() {
    if (IsFrameSuspended()) return;
    if (worldFboActive_ || worldFboFlushed_ || !ShouldUseWorldFbo()) return;
    if (!EnsureWorldFbo()) return;

    FlushQuadBatch();
    GL::BindFramebuffer(GL_FRAMEBUFFER, worldFbo_);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, worldFboW_, worldFboH_);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    worldFboActive_ = true;
}

void GLRenderer::FlushWorldFbo() {
    if (IsFrameSuspended()) return;
    if (!worldFboActive_) return;
    FlushQuadBatch();
    worldFboActive_ = false;
    worldFboFlushed_ = true;

    GL::BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!worldTex_ || presentW_ <= 0 || presentH_ <= 0) return;
    int wph = GetWorldPresentHeight();
    if (worldTopClipPhys_ >= wph) return;

    if (worldTopClipPhys_ > 0 || wph < presentH_) {
        ApplyPhysicalScissor(0, worldTopClipPhys_, presentW_, wph);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glViewport(presentX_, presentY_, presentW_, presentH_);

    GL::UseProgram(texProg_);
    GL::Uniform2f(texLocViewport_, static_cast<float>(presentW_), static_cast<float>(presentH_));
    GL::Uniform1i(texLocSampler_, 0);
    GL::Uniform1f(texLocAlpha_, 1.0f);
    GL::Uniform1f(texLocFadeBlack_, 0.0f);
    GL::Uniform1f(texLocFlashWhite_, 0.0f);
    GL::Uniform1i(texLocOpaque_, 1);
    GL::Uniform1i(texLocFilterMode_, 3);
    GL::Uniform2f(texLocTexSize_, static_cast<float>(worldFboW_), static_cast<float>(worldFboH_));
    GL::Uniform2f(texLocMaxTexel_, -1.0f, -1.0f);

    GL::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, worldTex_);

    float pw = static_cast<float>(presentW_);
    float quadH = static_cast<float>(wph);
    float du = (worldFboW_ > 0) ? (worldSubX_ / static_cast<float>(worldFboW_)) : 0.0f;
    float dv = (worldFboH_ > 0) ? (worldSubY_ / static_cast<float>(worldFboH_)) : 0.0f;
    float u0 = du;
    float u1 = 1.0f + du;
    float v0 = 1.0f - dv;
    float v1 = -dv;
    const float verts[24] = {
        0.0f, 0.0f,  u0, v0,
        pw,   0.0f,  u1, v0,
        pw,   quadH, u1, v1,
        0.0f, 0.0f,  u0, v0,
        pw,   quadH, u1, v1,
        0.0f, quadH, u0, v1,
    };

    if (backend_ == GLBackend::GL33) {
        GL::BindVertexArray(quadVao_);
        GL::BindBuffer(GL_ARRAY_BUFFER, quadVbo_);
        GL::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quadVboCapacityVerts_ * sizeof(float) * 4), nullptr, GL_STREAM_DRAW);
        GL::BufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        GL::BindVertexArray(0);
    } else {
        GL::BindBuffer(GL_ARRAY_BUFFER, quadVbo_);
        GL::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quadVboCapacityVerts_ * sizeof(float) * 4), nullptr, GL_STREAM_DRAW);
        GL::BufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
        GL::EnableVertexAttribArray(0);
        GL::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(0));
        GL::EnableVertexAttribArray(1);
        GL::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(sizeof(float) * 2));
        glDrawArrays(GL_TRIANGLES, 0, 6);
        GL::DisableVertexAttribArray(1);
        GL::DisableVertexAttribArray(0);
        GL::BindBuffer(GL_ARRAY_BUFFER, 0);
    }
}

void GLRenderer::ClearBackbuffer() {
    if (IsFrameSuspended()) return;
    if (!hdc_ || !hglrc_ || clientW_ <= 0 || clientH_ <= 0) return;
    FlushQuadBatch();
    EnsureGLContextCurrent();
    if (GL::BindFramebuffer) {
        GL::BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    worldFboActive_ = false;
    worldFboFlushed_ = false;
    worldTopClipLogical_ = 0;
    worldTopClipPhys_ = 0;
    waterExtensionDrawn_ = false;
    gradDrawnThisFrame_ = false;
    skyUpperDrawnThisFrame_ = false;
    needsFrameClear_ = false;
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, clientW_, clientH_);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

bool GLRenderer::EnsureFrameStarted() {
    if (!initialized_ || !hdc_ || !hglrc_ || IsFrameSuspended()) return false;
    if (needsFrameClear_) ClearBackbuffer();
    return true;
}

void GLRenderer::SetFocus(int x, int y) {
    focusX_ = x;
    focusY_ = y;
}

void GLRenderer::SetClipRect(int x0, int y0, int x1, int y1) {
    int nx0 = std::clamp(x0, 0, renderW_);
    int ny0 = std::clamp(y0, 0, renderH_);
    int nx1 = std::clamp(x1, 0, renderW_);
    int ny1 = std::clamp(y1, 0, renderH_);
    if (nx0 != clipX0_ || ny0 != clipY0_ || nx1 != clipX1_ || ny1 != clipY1_) {
        FlushQuadBatch();
        clipX0_ = nx0;
        clipY0_ = ny0;
        clipX1_ = nx1;
        clipY1_ = ny1;
    }
}

void GLRenderer::ApplyPhysicalScissor(int px0, int py0, int px1, int py1) {
    FlushQuadBatch();
    px0 = std::clamp(px0, 0, presentW_);
    px1 = std::clamp(px1, 0, presentW_);
    py0 = std::clamp(py0, 0, presentH_);
    py1 = std::clamp(py1, 0, presentH_);

    int glX = presentX_ + px0;
    int glY = presentY_ + (presentH_ - py1);
    int glW = std::max(0, px1 - px0);
    int glH = std::max(0, py1 - py0);

    glEnable(GL_SCISSOR_TEST);
    glScissor(glX, glY, glW, glH);
}

void GLRenderer::ApplyScissor() {
    if (worldFboActive_) {
        // When a chat bar is active, let world draws populate rows above the chat seam inside the offscreen FBO
        // so 5-tap bicubic filtering and sub-pixel interpolation sample real world pixels instead of black.
        // FlushWorldFbo hard-scissors the final blit at worldTopClipPhys_.
        int top = (worldTopClipLogical_ > 0 && clipY0_ == worldTopClipLogical_) ? 0 : clipY0_;
        int glX = std::clamp(clipX0_, 0, worldFboW_);
        int glX1 = std::clamp(clipX1_, 0, worldFboW_);
        int glY0 = std::clamp(top, 0, worldFboH_);
        int glY1 = std::clamp(std::max(top, clipY1_), 0, worldFboH_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(glX, worldFboH_ - glY1, std::max(0, glX1 - glX), std::max(0, glY1 - glY0));
        return;
    }

    if (presentW_ <= 0 || presentH_ <= 0 || renderW_ <= 0 || renderH_ <= 0) return;
    float sx = static_cast<float>(presentW_) / static_cast<float>(renderW_);
    int targetH = uiMode_ ? presentH_ : GetWorldPresentHeight();
    float sy = static_cast<float>(targetH) / static_cast<float>(renderH_);

    int px0 = static_cast<int>(std::floor(clipX0_ * sx));
    int px1 = static_cast<int>(std::ceil(clipX1_ * sx));
    int py0 = static_cast<int>(std::floor(clipY0_ * sy));
    int py1 = static_cast<int>(std::ceil(clipY1_ * sy));
    if (worldTopClipPhys_ > 0 && clipY0_ > 0 && clipY0_ == worldTopClipLogical_) {
        py0 = uiMode_ ? worldTopClipPhys_ : std::max(py0, worldTopClipPhys_);
    }
    if (uiMode_ && clipY1_ >= renderH_) {
        py1 = presentH_;
    }

    px0 = std::clamp(px0, 0, presentW_);
    px1 = std::clamp(px1, 0, presentW_);
    py0 = std::clamp(py0, 0, presentH_);
    py1 = std::clamp(py1, 0, presentH_);

    int glX = presentX_ + px0;
    int glY = presentY_ + (presentH_ - py1);
    int glW = std::max(0, px1 - px0);
    int glH = std::max(0, py1 - py0);

    glEnable(GL_SCISSOR_TEST);
    glScissor(glX, glY, glW, glH);
}

void GLRenderer::SetBasePaletteEntries(int paletteGroup, const W2::ColourPalette* pal) {
    if (!pal) return;
    int count = pal->usedCount;
    if (count < 0) count = 0;
    if (count > 256) count = 256;
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        int idx = pal->usedList[i];
        if (idx <= 0 || idx >= 256) continue;
        uint8_t r = static_cast<uint8_t>(std::clamp<int>(pal->rgb[idx][0], 0, 255));
        uint8_t g = static_cast<uint8_t>(std::clamp<int>(pal->rgb[idx][1], 0, 255));
        uint8_t b = static_cast<uint8_t>(std::clamp<int>(pal->rgb[idx][2], 0, 255));
        uint32_t col = (0xFFu << 24) |
                       (static_cast<uint32_t>(b) << 16) |
                       (static_cast<uint32_t>(g) << 8) |
                       static_cast<uint32_t>(r);
        if (basePalette_[idx] != col) {
            basePalette_[idx] = col;
            changed = true;
        }
        if (paletteGroup >= 1 && paletteGroup <= 3) {
            paletteGroup_[idx] = static_cast<uint8_t>(paletteGroup);
        }
    }
    basePalette_[0] = 0x00000000u;

    // If landscape palette changed, mark landscapes for refresh
    if (changed && (paletteGroup == 3 || paletteGroup == 0)) {
        for (int i = 1; i < 4; ++i) {
            if (lands_[i].img) lands_[i].dirty.MarkAll();
        }
    }
}

void GLRenderer::SetSinglePaletteEntry(int index, uint8_t r, uint8_t g, uint8_t b) {
    if (index <= 0 || index >= 256) return;
    uint32_t col = (0xFFu << 24) |
                   (static_cast<uint32_t>(b) << 16) |
                   (static_cast<uint32_t>(g) << 8) |
                   static_cast<uint32_t>(r);
    if (basePalette_[index] == col) return;
    basePalette_[index] = col;
    for (int i = 1; i < 4; ++i) {
        if (lands_[i].img) lands_[i].dirty.MarkAll();
    }
}

void GLRenderer::SetFadeState(float fadeBlack, float flashWhite) {
    float nf = std::clamp(fadeBlack, 0.0f, 1.0f);
    float nw = std::clamp(flashWhite, 0.0f, 1.0f);
    if (nf != fadeBlack_ || nw != flashWhite_) {
        FlushQuadBatch();
        fadeBlack_ = nf;
        flashWhite_ = nw;
    }
}

void GLRenderer::RegisterTrueColorBitmap(W2::BitmapImage* bmp, TrueColorBitmap&& data) {
    if (!bmp) return;
    trueColorBitmaps_[bmp] = std::move(data);
    if (cachedGradBmp_ == bmp) {
        cachedGradBmp_ = nullptr;
    }
}

void GLRenderer::UnregisterTrueColorBitmap(W2::BitmapImage* bmp) {
    if (!bmp) return;
    trueColorBitmaps_.erase(bmp);
    if (cachedGradBmp_ == bmp) {
        cachedGradBmp_ = nullptr;
        gradTopColorIdx_ = -1;
        gradTopTrueColor_ = 0;
    }
}

bool GLRenderer::LoadSpriteFromStream(int paletteGroup, int bankId, int spriteId, void* w2Stream) {
    if (spriteId < 1 || spriteId >= 1024 || sprites_[spriteId]) return false;
    auto spr = std::make_unique<TrueColorSprite>();
    if (!LoadSpriteFromW2Stream(w2Stream, paletteGroup, bankId, *spr)) {
        return false;
    }
    if (spriteId == kDebrisSpriteId) largeDebris_ = IsLargeDebrisSprite(*spr);
    sprites_[spriteId] = std::move(spr);
    return true;
}

bool GLRenderer::LoadSpriteFromFile(int paletteGroup, int bankId, int spriteId, const char* filename) {
    if (spriteId < 1 || spriteId >= 1024 || sprites_[spriteId]) return false;
    auto spr = std::make_unique<TrueColorSprite>();
    if (!LoadSpriteFromDiskFile(filename, paletteGroup, bankId, *spr)) {
        return false;
    }
    if (spriteId == kDebrisSpriteId) largeDebris_ = IsLargeDebrisSprite(*spr);
    sprites_[spriteId] = std::move(spr);
    return true;
}

bool GLRenderer::GetSpriteInfo(int spriteId, uint32_t* outSpeed, int* outFlags, int* outFrameCount) const {
    if (spriteId < 1 || spriteId >= 1024 || !sprites_[spriteId]) return false;
    sprites_[spriteId]->GetInfo(outSpeed, outFlags, outFrameCount);
    return true;
}

bool GLRenderer::DestroySprite(int spriteId) {
    if (spriteId < 1 || spriteId >= 1024 || !sprites_[spriteId]) return false;
    FlushQuadBatch();
    if (initialized_ && hdc_ && hglrc_) {
        EnsureGLContextCurrent();
        sprites_[spriteId]->ReleaseTextures();
    }
    sprites_[spriteId].reset();
    if (spriteId == kDebrisSpriteId) largeDebris_ = false;
    return true;
}

void GLRenderer::FlushBank(int bankId) {
    if (bankId <= 0) return;
    for (int i = 1; i < 1024; ++i) {
        if (sprites_[i] && sprites_[i]->bankId == bankId) {
            DestroySprite(i);
        }
    }
}

GLenum GLRenderer::GetTextureFilterGL() const {
    return (GetConfig().textureFilter == TextureFilter::Nearest) ? GL_NEAREST : GL_LINEAR;
}

bool GLRenderer::CreateLandscape(int landId, W2::BitmapImage* fgMask, W2::BitmapImage* landImg) {
    if (landId < 1 || landId >= 4 || !landImg || !landImg->pixels) return false;
    DestroyLandscape(landId);

    LandSlot& slot = lands_[landId];
    slot.img = landImg;
    slot.width = landImg->width;
    slot.height = landImg->height;
    slot.texWidth = AlignTexDim(slot.width);
    slot.texHeight = AlignTexDim(slot.height);
    slot.dirty.MarkAll();

    const size_t pixelCount = static_cast<size_t>(slot.width) * static_cast<size_t>(slot.height);
    auto tcIt = trueColorBitmaps_.find(landImg);
    if (tcIt != trueColorBitmaps_.end() &&
        tcIt->second.width == slot.width &&
        tcIt->second.height == slot.height &&
        tcIt->second.rawIndices.size() == pixelCount) {
        const TrueColorBitmap& tc = tcIt->second;
        slot.trueColorPixels.resize(pixelCount);
        for (size_t i = 0; i < pixelCount; ++i) {
            slot.trueColorPixels[i] = tc.paletteRGBA[tc.rawIndices[i]];
        }
        slot.origIndices.resize(pixelCount);
        for (int row = 0; row < slot.height; ++row) {
            std::memcpy(slot.origIndices.data() + static_cast<size_t>(row) * static_cast<size_t>(slot.width),
                        landImg->pixels + static_cast<size_t>(row) * static_cast<size_t>(landImg->strideBytes),
                        static_cast<size_t>(slot.width));
        }
        if (fgMask && fgMask->pixels && fgMask->bitDepth == 1 &&
            fgMask->width == slot.width && fgMask->height == slot.height &&
            fgMask->strideBytes > 0) {
            slot.fgMask = fgMask;
            slot.maskStrideBytes = fgMask->strideBytes;
            const size_t maskBytes = static_cast<size_t>(fgMask->strideBytes) * static_cast<size_t>(slot.height);
            slot.origMaskBits.assign(fgMask->pixels, fgMask->pixels + maskBytes);
        }
        trueColorBitmaps_.erase(tcIt);
    }

    if (initialized_) {
        wglMakeCurrent(hdc_, hglrc_);
        glGenTextures(1, &slot.tex);
        glBindTexture(GL_TEXTURE_2D, slot.tex);
        GLenum filt = GetTextureFilterGL();
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrapMode_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
        std::vector<uint32_t> blank;
        const void* initData = nullptr;
        if (slot.texWidth != slot.width || slot.texHeight != slot.height) {
            blank.assign(static_cast<size_t>(slot.texWidth) * static_cast<size_t>(slot.texHeight), 0);
            initData = blank.data();
        }
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, slot.texWidth, slot.texHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, initData);
        glBindTexture(GL_TEXTURE_2D, 0);
        RefreshLandscapeIfDirty(landId);
    }
    Log("Created OpenGL landscape #%d (%dx%d, tex=%dx%d, trueColor=%d)",
        landId, slot.width, slot.height, slot.texWidth, slot.texHeight,
        slot.trueColorPixels.empty() ? 0 : 1);
    return true;
}

void GLRenderer::UploadLandscapeRect(LandSlot& slot, int x0, int y0, int x1, int y1) {
    x0 = std::clamp(x0, 0, slot.width);
    y0 = std::clamp(y0, 0, slot.height);
    x1 = std::clamp(x1, 0, slot.width);
    y1 = std::clamp(y1, 0, slot.height);
    int w = x1 - x0;
    int h = y1 - y0;
    if (w <= 0 || h <= 0) return;

    scratchRGBA_.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    const int stride = slot.img->strideBytes;
    const uint8_t* pixels = slot.img->pixels;
    const bool hasTrueColor = !slot.trueColorPixels.empty() &&
                              slot.origIndices.size() == slot.trueColorPixels.size();
    const bool hasMask = hasTrueColor && slot.fgMask && slot.fgMask->pixels &&
                         slot.maskStrideBytes > 0 && !slot.origMaskBits.empty();

    if (hasTrueColor) {
        const uint32_t* tcPixels = slot.trueColorPixels.data();
        const uint8_t* origIndices = slot.origIndices.data();
        const uint8_t* curMask = hasMask ? slot.fgMask->pixels : nullptr;
        const uint8_t* origMask = hasMask ? slot.origMaskBits.data() : nullptr;
        const int maskStride = slot.maskStrideBytes;

        for (int row = 0; row < h; ++row) {
            const int y = y0 + row;
            const uint8_t* srcRow = pixels + y * stride + x0;
            const uint8_t* origRow = origIndices + static_cast<size_t>(y) * static_cast<size_t>(slot.width) + x0;
            const uint32_t* tcRow = tcPixels + static_cast<size_t>(y) * static_cast<size_t>(slot.width) + x0;
            const uint8_t* curMaskRow = hasMask ? (curMask + y * maskStride) : nullptr;
            const uint8_t* origMaskRow = hasMask ? (origMask + y * maskStride) : nullptr;
            uint32_t* dstRow = scratchRGBA_.data() + static_cast<size_t>(row) * w;
            for (int col = 0; col < w; ++col) {
                const uint8_t idx = srcRow[col];
                if (idx == 0) {
                    dstRow[col] = 0u;
                } else if (idx == origRow[col]) {
                    const int x = x0 + col;
                    const bool maskUnchanged = !hasMask ||
                        (((curMaskRow[x >> 3] ^ origMaskRow[x >> 3]) & (1u << (x & 7))) == 0);
                    dstRow[col] = maskUnchanged ? tcRow[col] : basePalette_[idx];
                } else {
                    dstRow[col] = basePalette_[idx];
                }
            }
        }
    } else {
        for (int row = 0; row < h; ++row) {
            const uint8_t* srcRow = pixels + (y0 + row) * stride + x0;
            uint32_t* dstRow = scratchRGBA_.data() + static_cast<size_t>(row) * w;
            for (int col = 0; col < w; ++col) {
                dstRow[col] = basePalette_[srcRow[col]];
            }
        }
    }

    glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, scratchRGBA_.data());
}

void GLRenderer::RefreshLandscapeIfDirty(int landId) {
    if (IsFrameSuspended()) return;
    LandSlot& slot = lands_[landId];
    if (!slot.dirty.IsDirty() || !slot.img || !slot.img->pixels || !slot.tex) return;

    FlushQuadBatch();
    EnsureGLContextCurrent();
    glBindTexture(GL_TEXTURE_2D, slot.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    if (slot.dirty.IsDirtyAll()) {
        UploadLandscapeRect(slot, 0, 0, slot.width, slot.height);
    } else {
        for (const DirtyRect& dr : slot.dirty.Rects()) {
            UploadLandscapeRect(slot, dr.x0, dr.y0, dr.x1, dr.y1);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    slot.dirty.Clear();
}

void GLRenderer::UpdateLandscape(int landId, int x0, int y0, int x1, int y1) {
    if (landId < 1 || landId >= 4) return;
    LandSlot& slot = lands_[landId];
    if (!slot.img || !slot.img->pixels) return;
    slot.dirty.Add(x0, y0, x1, y1, slot.width, slot.height);
}

bool GLRenderer::DestroyLandscape(int landId) {
    if (landId < 1 || landId >= 4) return false;
    LandSlot& slot = lands_[landId];
    if (!slot.img && !slot.tex) return false;
    FlushQuadBatch();
    if (slot.tex && initialized_ && hdc_ && hglrc_) {
        EnsureGLContextCurrent();
        glDeleteTextures(1, &slot.tex);
    }
    slot = LandSlot{};
    return true;
}

void GLRenderer::FlushQuadBatch() {
    if (!quadBatchOpen_ || quadBatchVerts_.empty() || backend_ == GLBackend::GL11) {
        quadBatchVerts_.clear();
        quadBatchOpen_ = false;
        return;
    }

    EnsureGLContextCurrent();
    const GLQuadBatchKey& key = quadBatchKey_;
    if (worldFboActive_) {
        glViewport(0, 0, worldFboW_, worldFboH_);
    } else {
        int vpPhysH = key.physicalSpace ? presentH_ : GetWorldPresentHeight();
        glViewport(presentX_, presentY_ + (presentH_ - vpPhysH), presentW_, vpPhysH);
    }
    if (!key.customScissor) {
        ApplyScissor();
    }

    GL::UseProgram(texProg_);
    GL::Uniform2f(texLocViewport_, key.vpW, key.vpH);
    GL::Uniform1i(texLocSampler_, 0);
    GL::Uniform1f(texLocAlpha_, key.alpha);
    GL::Uniform1f(texLocFadeBlack_, key.fadeBlack);
    GL::Uniform1f(texLocFlashWhite_, key.flash);
    GL::Uniform1i(texLocOpaque_, key.opaqueNoKey ? 1 : 0);
    GL::Uniform1i(texLocFilterMode_, key.effectiveFilter);
    GL::Uniform2f(texLocTexSize_, key.texW, key.texH);
    GL::Uniform2f(texLocMaxTexel_, key.maxX, key.maxY);

    GL::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, key.tex);

    const size_t vertCount = quadBatchVerts_.size() / 4;
    const GLsizeiptr dataBytes = static_cast<GLsizeiptr>(quadBatchVerts_.size() * sizeof(float));
    if (vertCount > quadVboCapacityVerts_) {
        quadVboCapacityVerts_ = vertCount;
    }
    const GLsizeiptr capBytes = static_cast<GLsizeiptr>(quadVboCapacityVerts_ * sizeof(float) * 4);

    if (backend_ == GLBackend::GL33) {
        GL::BindVertexArray(quadVao_);
        GL::BindBuffer(GL_ARRAY_BUFFER, quadVbo_);
        GL::BufferData(GL_ARRAY_BUFFER, capBytes, nullptr, GL_STREAM_DRAW);
        GL::BufferSubData(GL_ARRAY_BUFFER, 0, dataBytes, quadBatchVerts_.data());
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertCount));
        GL::BindVertexArray(0);
    } else {
        GL::BindBuffer(GL_ARRAY_BUFFER, quadVbo_);
        GL::BufferData(GL_ARRAY_BUFFER, capBytes, nullptr, GL_STREAM_DRAW);
        GL::BufferSubData(GL_ARRAY_BUFFER, 0, dataBytes, quadBatchVerts_.data());
        GL::EnableVertexAttribArray(0);
        GL::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(0));
        GL::EnableVertexAttribArray(1);
        GL::VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(sizeof(float) * 2));
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertCount));
        GL::DisableVertexAttribArray(1);
        GL::DisableVertexAttribArray(0);
        GL::BindBuffer(GL_ARRAY_BUFFER, 0);
    }

    quadBatchVerts_.clear();
    quadBatchOpen_ = false;
}

void GLRenderer::DrawTexturedQuad(GLuint tex, float x0, float y0, float x1, float y1,
                                  float u0, float v0, float u1, float v1,
                                  int paletteGroup, float alpha, bool opaqueNoKey,
                                  int filterMode, float texW, float texH,
                                  bool physicalSpace, bool customScissor,
                                  float clampW, float clampH) {
    if (!initialized_ || !tex || presentW_ <= 0 || presentH_ <= 0) return;
    if (!EnsureFrameStarted()) return;

    if (physicalSpace) {
        if (worldFboActive_) FlushWorldFbo();
    } else if (!worldFboActive_ && !worldFboFlushed_ && ShouldUseWorldFbo()) {
        BeginWorldFbo();
    }

    float vpW = physicalSpace ? static_cast<float>(presentW_) : static_cast<float>(renderW_);
    float vpH = physicalSpace ? static_cast<float>(presentH_) : static_cast<float>(renderH_);

    if (backend_ == GLBackend::GL11) {
        if (worldFboActive_) {
            glViewport(0, 0, worldFboW_, worldFboH_);
        } else {
            int vpPhysH = physicalSpace ? presentH_ : GetWorldPresentHeight();
            glViewport(presentX_, presentY_ + (presentH_ - vpPhysH), presentW_, vpPhysH);
        }
        if (!customScissor) {
            ApplyScissor();
        }
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0.0, static_cast<double>(vpW), static_cast<double>(vpH), 0.0, -1.0, 1.0);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

        if (opaqueNoKey) {
            glDisable(GL_ALPHA_TEST);
            if (alpha >= 0.999f) {
                glDisable(GL_BLEND);
            } else {
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            }
        } else {
            glEnable(GL_ALPHA_TEST);
            glAlphaFunc(GL_GREATER, 0.01f);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }

        float shade = 1.0f - fadeBlack_;
        glColor4f(shade, shade, shade, alpha);
        glBegin(GL_QUADS);
        glTexCoord2f(u0, v0); glVertex2f(x0, y0);
        glTexCoord2f(u1, v0); glVertex2f(x1, y0);
        glTexCoord2f(u1, v1); glVertex2f(x1, y1);
        glTexCoord2f(u0, v1); glVertex2f(x0, y1);
        glEnd();

        // Additive lightning flash pass on Palette 2 sprites
        if (paletteGroup == 2 && flashWhite_ > 0.001f) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            float f = flashWhite_ * shade;
            glColor4f(1.0f, 1.0f, 1.0f, f);
            glBegin(GL_QUADS);
            glTexCoord2f(u0, v0); glVertex2f(x0, y0);
            glTexCoord2f(u1, v0); glVertex2f(x1, y0);
            glTexCoord2f(u1, v1); glVertex2f(x1, y1);
            glTexCoord2f(u0, v1); glVertex2f(x0, y1);
            glEnd();
        }

        glDisable(GL_ALPHA_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_TEXTURE_2D);
        return;
    }

    float maxX = (clampW > 0.0f) ? (clampW - 1.0f) : -1.0f;
    float maxY = (clampH > 0.0f) ? (clampH - 1.0f) : -1.0f;
    int effectiveFilter = (worldFboActive_ && filterMode == 1) ? 2 : filterMode;

    GLQuadBatchKey key;
    key.tex = tex;
    key.vpW = vpW;
    key.vpH = vpH;
    key.alpha = alpha;
    key.fadeBlack = fadeBlack_;
    key.flash = (paletteGroup == 2) ? flashWhite_ : 0.0f;
    key.effectiveFilter = effectiveFilter;
    key.texW = texW;
    key.texH = texH;
    key.maxX = maxX;
    key.maxY = maxY;
    key.opaqueNoKey = opaqueNoKey;
    key.physicalSpace = physicalSpace;
    key.customScissor = customScissor;

    constexpr size_t kMaxBatchFloats = 1024 * 6 * 4;
    if (quadBatchOpen_ && (!(key == quadBatchKey_) || quadBatchVerts_.size() + 24 > kMaxBatchFloats)) {
        FlushQuadBatch();
    }
    if (!quadBatchOpen_) {
        quadBatchKey_ = key;
        quadBatchOpen_ = true;
    }

    const float verts[24] = {
        x0, y0, u0, v0,
        x1, y0, u1, v0,
        x1, y1, u1, v1,
        x0, y0, u0, v0,
        x1, y1, u1, v1,
        x0, y1, u0, v1,
    };
    quadBatchVerts_.insert(quadBatchVerts_.end(), verts, verts + 24);
}

void GLRenderer::DrawSolidTriangles(const float* xyVerts, int vertexCount, int colorIdx,
                                    bool physicalSpace, bool customScissor,
                                    uint32_t overrideColor) {
    if (!initialized_ || vertexCount < 3 || presentW_ <= 0 || presentH_ <= 0) return;
    if (!EnsureFrameStarted()) return;

    FlushQuadBatch();

    if (physicalSpace) {
        if (worldFboActive_) FlushWorldFbo();
    } else if (!worldFboActive_ && !worldFboFlushed_ && ShouldUseWorldFbo()) {
        BeginWorldFbo();
    }

    uint32_t rgba = (overrideColor != 0) ? overrideColor : basePalette_[colorIdx & 0xFF];
    float r = static_cast<float>(rgba & 0xFF) / 255.0f;
    float g = static_cast<float>((rgba >> 8) & 0xFF) / 255.0f;
    float b = static_cast<float>((rgba >> 16) & 0xFF) / 255.0f;
    int group = paletteGroup_[colorIdx & 0xFF];

    if (worldFboActive_) {
        glViewport(0, 0, worldFboW_, worldFboH_);
    } else {
        int vpPhysH = physicalSpace ? presentH_ : GetWorldPresentHeight();
        glViewport(presentX_, presentY_ + (presentH_ - vpPhysH), presentW_, vpPhysH);
    }
    if (!customScissor) {
        ApplyScissor();
    }

    float vpW = physicalSpace ? static_cast<float>(presentW_) : static_cast<float>(renderW_);
    float vpH = physicalSpace ? static_cast<float>(presentH_) : static_cast<float>(renderH_);

    if (backend_ == GLBackend::GL11) {
        if (group == 2 && flashWhite_ > 0.0f) {
            r += (1.0f - r) * flashWhite_;
            g += (1.0f - g) * flashWhite_;
            b += (1.0f - b) * flashWhite_;
        }
        if (fadeBlack_ > 0.0f) {
            float s = 1.0f - fadeBlack_;
            r *= s;
            g *= s;
            b *= s;
        }
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0.0, static_cast<double>(vpW), static_cast<double>(vpH), 0.0, -1.0, 1.0);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        glDisable(GL_TEXTURE_2D);
        glDisable(GL_ALPHA_TEST);
        glColor4f(r, g, b, 1.0f);
        glBegin(GL_TRIANGLES);
        for (int i = 0; i < vertexCount; ++i) {
            glVertex2f(xyVerts[2 * i + 0], xyVerts[2 * i + 1]);
        }
        glEnd();
        return;
    }

    GL::UseProgram(solidProg_);
    GL::Uniform2f(solidLocViewport_, vpW, vpH);
    GL::Uniform4f(solidLocColor_, r, g, b, 1.0f);
    GL::Uniform1f(solidLocFadeBlack_, fadeBlack_);
    GL::Uniform1f(solidLocFlashWhite_, (group == 2) ? flashWhite_ : 0.0f);

    if (backend_ == GLBackend::GL33) {
        GL::BindVertexArray(solidVao_);
        GL::BindBuffer(GL_ARRAY_BUFFER, solidVbo_);
        if (static_cast<size_t>(vertexCount) > solidVboCapacity_) {
            solidVboCapacity_ = static_cast<size_t>(vertexCount) * 2;
            GL::BufferData(GL_ARRAY_BUFFER,
                           static_cast<GLsizeiptr>(solidVboCapacity_ * sizeof(float) * 2),
                           nullptr, GL_STREAM_DRAW);
        }
        GL::BufferSubData(GL_ARRAY_BUFFER, 0,
                          static_cast<GLsizeiptr>(vertexCount * sizeof(float) * 2),
                          xyVerts);
        glDrawArrays(GL_TRIANGLES, 0, vertexCount);
        GL::BindVertexArray(0);
    } else {
        GL::BindBuffer(GL_ARRAY_BUFFER, solidVbo_);
        if (static_cast<size_t>(vertexCount) > solidVboCapacity_) {
            solidVboCapacity_ = static_cast<size_t>(vertexCount) * 2;
            GL::BufferData(GL_ARRAY_BUFFER,
                           static_cast<GLsizeiptr>(solidVboCapacity_ * sizeof(float) * 2),
                           nullptr, GL_STREAM_DRAW);
        }
        GL::BufferSubData(GL_ARRAY_BUFFER, 0,
                          static_cast<GLsizeiptr>(vertexCount * sizeof(float) * 2),
                          xyVerts);
        GL::EnableVertexAttribArray(0);
        GL::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 2, reinterpret_cast<void*>(0));
        glDrawArrays(GL_TRIANGLES, 0, vertexCount);
        GL::DisableVertexAttribArray(0);
        GL::BindBuffer(GL_ARRAY_BUFFER, 0);
    }
}

void GLRenderer::DrawSprite(int xFp, int yFp, int spriteIdAndFlags, int frameFp) {
    if (IsFrameSuspended()) return;
    if (!initialized_) return;
    int spriteId = spriteIdAndFlags & 0xFFFF;
    if (spriteId < 1 || spriteId >= 1024 || !sprites_[spriteId]) return;

    TrueColorSprite& spr = *sprites_[spriteId];
    int frameIdx = spr.SelectFrameIndex(frameFp);
    if (frameIdx < 0) return;

    const SpriteFrame& frMeta = spr.frames[frameIdx];
    if (frMeta.width <= 0 || frMeta.height <= 0) return;

    const bool xFlip = (spriteIdAndFlags & 0x40000) != 0;
    const bool tileH = (spriteIdAndFlags & 0x10000) != 0;
    int filterMode = (GetConfig().textureFilter == TextureFilter::Bicubic) ? 1 : 0;

    if (uiMode_) {
        float sx = static_cast<float>(presentW_) / static_cast<float>(renderW_);
        float physFocusX = static_cast<float>(focusX_) * sx;
        float physFocusY = ComputeUIFocusY();
        float relX = static_cast<float>(xFlip ? (frMeta.ox + (xFp >> 16) - frMeta.width)
                                              : ((xFp >> 16) - frMeta.ox));
        float relY = static_cast<float>((yFp >> 16) - frMeta.oy);
        float qx0 = physFocusX + relX * uiScaleX_;
        float qy0 = physFocusY + relY * uiScaleY_;
        float qw = static_cast<float>(frMeta.width) * uiScaleX_;
        float qh = static_cast<float>(frMeta.height) * uiScaleY_;

        if (qy0 + qh <= 0.0f || qy0 >= static_cast<float>(presentH_)) return;
        if (!tileH && (qx0 + qw <= 0.0f || qx0 >= static_cast<float>(presentW_))) return;

        if (!spr.EnsureFrameUploaded(frameIdx, GetTextureFilterGL(), supportsNPOT_, clampWrapMode_)) return;
        const SpriteFrame& fr = spr.frames[frameIdx];
        if (!fr.texture) return;

        float uMax = static_cast<float>(fr.width) / static_cast<float>(fr.texWidth);
        float vMax = static_cast<float>(fr.height) / static_cast<float>(fr.texHeight);
        float u0 = xFlip ? uMax : 0.0f;
        float u1 = xFlip ? 0.0f : uMax;
        bool padded = (fr.texWidth != fr.width || fr.texHeight != fr.height);
        float cW = padded ? static_cast<float>(fr.width) : 0.0f;
        float cH = padded ? static_cast<float>(fr.height) : 0.0f;

        if (tileH && qw > 0.5f) {
            float cLeft = static_cast<float>(clipX0_) * sx;
            float cRight = static_cast<float>(clipX1_) * sx;
            float x = qx0;
            while (x < cLeft) x += qw;
            while (x > cLeft) x -= qw;
            while (x < cRight) {
                DrawTexturedQuad(fr.texture,
                                 x, qy0, x + qw, qy0 + qh,
                                 u0, 0.0f, u1, vMax,
                                 spr.paletteGroup, 1.0f, false,
                                 filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                                 true, false, cW, cH);
                x += qw;
            }
        } else {
            DrawTexturedQuad(fr.texture,
                             qx0, qy0, qx0 + qw, qy0 + qh,
                             u0, 0.0f, u1, vMax,
                             spr.paletteGroup, 1.0f, false,
                             filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                             true, false, cW, cH);
        }
        return;
    }

    float fx = std::floor(static_cast<float>(xFp) / 65536.0f + 0.5f);
    float fy = std::floor(static_cast<float>(yFp) / 65536.0f + 0.5f);
    float spriteAlpha = 1.0f;
    if (largeDebris_ && spriteId == kDebrisSpriteId && gradDrawnThisFrame_) {
        const float dy = (static_cast<float>(focusY_) + fy) - static_cast<float>(lastGradY0_ + 8);
        if (dy <= 0.0f) return;
        if (dy < kLargeDebrisFadePx) {
            const float t = dy / kLargeDebrisFadePx;
            spriteAlpha = t * t * (3.0f - 2.0f * t);
        }
    }
    float drawX = xFlip ? (static_cast<float>(frMeta.ox + focusX_ - frMeta.width) + fx)
                        : (static_cast<float>(focusX_ - frMeta.ox) + fx);
    float drawY = static_cast<float>(focusY_ - frMeta.oy) + fy;
    float fw = static_cast<float>(frMeta.width);
    float fh = static_cast<float>(frMeta.height);

    const float cullTop = static_cast<float>((worldTopClipLogical_ > 0 && clipY0_ == worldTopClipLogical_) ? 0 : clipY0_);
    const float cullBot = static_cast<float>(clipY1_);
    const float cullLeft = static_cast<float>(clipX0_);
    const float cullRight = static_cast<float>(clipX1_);
    if (drawY + fh <= cullTop || drawY >= cullBot) return;
    if (!tileH && (drawX + fw <= cullLeft || drawX >= cullRight)) return;

    if (!spr.EnsureFrameUploaded(frameIdx, GetTextureFilterGL(), supportsNPOT_, clampWrapMode_)) return;
    const SpriteFrame& fr = spr.frames[frameIdx];
    if (!fr.texture) return;

    float uMax = static_cast<float>(fr.width) / static_cast<float>(fr.texWidth);
    float vMax = static_cast<float>(fr.height) / static_cast<float>(fr.texHeight);
    float u0 = xFlip ? uMax : 0.0f;
    float u1 = xFlip ? 0.0f : uMax;
    bool padded = (fr.texWidth != fr.width || fr.texHeight != fr.height);
    float cW = padded ? static_cast<float>(fr.width) : 0.0f;
    float cH = padded ? static_cast<float>(fr.height) : 0.0f;

    if (tileH) {
        float x = drawX;
        float c0 = cullLeft;
        float c1 = cullRight;
        while (x < c0) x += fw;
        while (x > c0) x -= fw;
        while (x < c1) {
            DrawTexturedQuad(fr.texture,
                             x, drawY, x + fw, drawY + fh,
                             u0, 0.0f, u1, vMax,
                             spr.paletteGroup, spriteAlpha, false,
                             filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                             false, false, cW, cH);
            x += fw;
        }
    } else {
        DrawTexturedQuad(fr.texture,
                         drawX, drawY, drawX + fw, drawY + fh,
                         u0, 0.0f, u1, vMax,
                         spr.paletteGroup, spriteAlpha, false,
                         filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                         false, false, cW, cH);
    }
}

void GLRenderer::DrawBitmap(int xFp, int yFp, W2::BitmapImage* img,
                            int sx0, int sy0, int sx1, int sy1, int flags) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !img || !img->pixels || img->bitDepth != 8) return;

    int w = sx1 - sx0;
    int h = sy1 - sy0;
    if (w <= 0 || h <= 0) return;

    // Clamp source rect safely to image bounds
    int cSx0 = std::clamp(sx0, 0, img->width);
    int cSy0 = std::clamp(sy0, 0, img->height);
    int cSx1 = std::clamp(sx1, 0, img->width);
    int cSy1 = std::clamp(sy1, 0, img->height);
    int cw = cSx1 - cSx0;
    int ch = cSy1 - cSy0;
    if (cw <= 0 || ch <= 0) return;

    float drawX = 0.0f, drawY = 0.0f;
    float qx0 = 0.0f, qy0 = 0.0f, qx1 = 0.0f, qy1 = 0.0f;
    if (uiMode_) {
        float sx = static_cast<float>(presentW_) / static_cast<float>(renderW_);
        float physFocusX = static_cast<float>(focusX_) * sx;
        float physFocusY = ComputeUIFocusY();
        float relX = static_cast<float>((sx0 - sx1) / 2 + (xFp >> 16) + (cSx0 - sx0));
        float relY = static_cast<float>((sy0 - sy1) / 2 + (yFp >> 16) + (cSy0 - sy0));
        qx0 = physFocusX + relX * uiScaleX_;
        qy0 = physFocusY + relY * uiScaleY_;
        qx1 = physFocusX + (relX + static_cast<float>(cw)) * uiScaleX_;
        qy1 = physFocusY + (relY + static_cast<float>(ch)) * uiScaleY_;
        if (qx1 <= 0.0f || qx0 >= static_cast<float>(presentW_) ||
            qy1 <= 0.0f || qy0 >= static_cast<float>(presentH_)) {
            return;
        }
    } else {
        drawX = static_cast<float>((sx0 - sx1) / 2 + focusX_ + (cSx0 - sx0)) + std::floor(static_cast<float>(xFp) / 65536.0f + 0.5f);
        drawY = static_cast<float>((sy0 - sy1) / 2 + focusY_ + (cSy0 - sy0)) + std::floor(static_cast<float>(yFp) / 65536.0f + 0.5f);
        const float cullTop = static_cast<float>((worldTopClipLogical_ > 0 && clipY0_ == worldTopClipLogical_) ? 0 : clipY0_);
        if (drawX + static_cast<float>(cw) <= static_cast<float>(clipX0_) || drawX >= static_cast<float>(clipX1_) ||
            drawY + static_cast<float>(ch) <= cullTop || drawY >= static_cast<float>(clipY1_)) {
            return;
        }
    }

    FlushQuadBatch();

    bool opaque = (flags & 0x400000) != 0;
    bool translucent = (flags & 0x800000) != 0;
    float alpha = translucent ? (5.0f / 6.0f) : 1.0f;

    scratchRGBA_.resize(static_cast<size_t>(cw) * static_cast<size_t>(ch));
    const int stride = img->strideBytes;
    const uint8_t* src = img->pixels;

    for (int row = 0; row < ch; ++row) {
        const uint8_t* srcRow = src + (cSy0 + row) * stride + cSx0;
        uint32_t* dstRow = scratchRGBA_.data() + static_cast<size_t>(row) * cw;
        if (opaque) {
            for (int col = 0; col < cw; ++col) {
                uint8_t idx = srcRow[col];
                dstRow[col] = (idx == 0) ? 0xFF000000u : basePalette_[idx];
            }
        } else {
            for (int col = 0; col < cw; ++col) {
                dstRow[col] = basePalette_[srcRow[col]];
            }
        }
    }

    EnsureGLContextCurrent();
    if (!dynBmpTex_) {
        glGenTextures(1, &dynBmpTex_);
        glBindTexture(GL_TEXTURE_2D, dynBmpTex_);
        GLenum filt = GetTextureFilterGL();
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrapMode_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
    } else {
        glBindTexture(GL_TEXTURE_2D, dynBmpTex_);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (cw > dynBmpTexW_ || ch > dynBmpTexH_) {
        dynBmpTexW_ = AlignTexDim(std::max(dynBmpTexW_, cw));
        dynBmpTexH_ = AlignTexDim(std::max(dynBmpTexH_, ch));
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, dynBmpTexW_, dynBmpTexH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cw, ch, GL_RGBA, GL_UNSIGNED_BYTE, scratchRGBA_.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    float u1 = static_cast<float>(cw) / static_cast<float>(dynBmpTexW_);
    float v1 = static_cast<float>(ch) / static_cast<float>(dynBmpTexH_);
    int filterMode = (GetConfig().textureFilter == TextureFilter::Bicubic) ? 1 : 0;

    if (uiMode_) {
        DrawTexturedQuad(dynBmpTex_,
                         qx0, qy0, qx1, qy1,
                         0.0f, 0.0f, u1, v1,
                         1, alpha, opaque,
                         filterMode, static_cast<float>(dynBmpTexW_), static_cast<float>(dynBmpTexH_),
                         true, false, static_cast<float>(cw), static_cast<float>(ch));
        return;
    }

    DrawTexturedQuad(dynBmpTex_,
                     drawX, drawY,
                     drawX + static_cast<float>(cw), drawY + static_cast<float>(ch),
                     0.0f, 0.0f, u1, v1,
                     1, alpha, opaque,
                     filterMode, static_cast<float>(dynBmpTexW_), static_cast<float>(dynBmpTexH_),
                     false, false, static_cast<float>(cw), static_cast<float>(ch));
}

void GLRenderer::DrawChatBitmap(W2::BitmapImage* img, int chatTextWidth, int chatLineHeight, float uiScaleX, float uiScaleY) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !img || !img->pixels || img->bitDepth != 8) return;
    if (!EnsureFrameStarted()) return;
    FlushQuadBatch();
    if (worldFboActive_) FlushWorldFbo();
    int bw = img->width;
    int bh = img->height;
    if (bw <= 0 || bh <= 0 || presentW_ <= 0 || presentH_ <= 0 || renderW_ <= 0 || renderH_ <= 0) return;

    scratchRGBA_.resize(static_cast<size_t>(bw) * static_cast<size_t>(bh));
    for (int row = 0; row < bh; ++row) {
        const uint8_t* srcRow = img->pixels + row * img->strideBytes;
        uint32_t* dstRow = scratchRGBA_.data() + static_cast<size_t>(row) * bw;
        for (int col = 0; col < bw; ++col) {
            uint8_t idx = srcRow[col];
            dstRow[col] = (idx == 0) ? 0xFF000000u : basePalette_[idx];
        }
    }

    EnsureGLContextCurrent();
    if (!dynBmpTex_) {
        glGenTextures(1, &dynBmpTex_);
        glBindTexture(GL_TEXTURE_2D, dynBmpTex_);
        GLenum filt = GetTextureFilterGL();
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrapMode_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
    } else {
        glBindTexture(GL_TEXTURE_2D, dynBmpTex_);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (bw > dynBmpTexW_ || bh > dynBmpTexH_) {
        dynBmpTexW_ = AlignTexDim(std::max(dynBmpTexW_, bw));
        dynBmpTexH_ = AlignTexDim(std::max(dynBmpTexH_, bh));
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, dynBmpTexW_, dynBmpTexH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, bw, bh, GL_RGBA, GL_UNSIGNED_BYTE, scratchRGBA_.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    float sx = static_cast<float>(presentW_) / static_cast<float>(renderW_);
    float sy = static_cast<float>(GetWorldPresentHeight()) / static_cast<float>(renderH_);
    int cLeft  = static_cast<int>(std::lround(clipX0_ * sx));
    int cTop   = static_cast<int>(std::lround(clipY0_ * sy));
    int cRight = static_cast<int>(std::lround(clipX1_ * sx));
    int cBot   = static_cast<int>(std::lround(clipY1_ * sy));
    if (cRight <= cLeft || cBot <= cTop) return;

    worldTopClipLogical_ = std::max(worldTopClipLogical_, clipY1_);
    worldTopClipPhys_ = std::max(worldTopClipPhys_, cBot);

    int textW = std::clamp(chatTextWidth, 0, bw);
    int playersW = bw - textW;
    float scaledH = static_cast<float>(bh) * uiScaleY;
    float topY = static_cast<float>(cBot) - scaledH;
    int filterMode = (GetConfig().textureFilter == TextureFilter::Bicubic) ? 1 : 0;
    float invTexW = 1.0f / static_cast<float>(dynBmpTexW_);
    float invTexH = 1.0f / static_cast<float>(dynBmpTexH_);

    int textClipRight = std::clamp(
        static_cast<int>(std::ceil(static_cast<float>(cRight) - static_cast<float>(playersW) * uiScaleX - 0.5f)),
        cLeft, cRight);

    // Fill chat background black across full width so zoomed-out space matches chat background
    {
        ApplyPhysicalScissor(cLeft, cTop, cRight, cBot);
        const float bgVerts[12] = {
            static_cast<float>(cLeft), topY,
            static_cast<float>(cRight), topY,
            static_cast<float>(cRight), static_cast<float>(cBot),
            static_cast<float>(cLeft), topY,
            static_cast<float>(cRight), static_cast<float>(cBot),
            static_cast<float>(cLeft), static_cast<float>(cBot),
        };
        DrawSolidTriangles(bgVerts, 6, 0, true, true);
    }

    // 1. Left-anchored message column
    if (textW > 0 && textClipRight > cLeft) {
        ApplyPhysicalScissor(cLeft, cTop, textClipRight, cBot);
        DrawTexturedQuad(dynBmpTex_,
                         static_cast<float>(cLeft), topY,
                         static_cast<float>(cLeft) + static_cast<float>(textW) * uiScaleX, static_cast<float>(cBot),
                         0.0f, 0.0f, static_cast<float>(textW) * invTexW, static_cast<float>(bh) * invTexH,
                         1, 1.0f, true,
                         filterMode, static_cast<float>(dynBmpTexW_), static_cast<float>(dynBmpTexH_),
                         true, true, static_cast<float>(bw), static_cast<float>(bh));
    }

    // 2. Right-anchored players column
    if (playersW > 0) {
        ApplyPhysicalScissor(cLeft, cTop, cRight, cBot);
        float px0 = static_cast<float>(cRight) - static_cast<float>(playersW) * uiScaleX;
        DrawTexturedQuad(dynBmpTex_,
                         px0, topY,
                         static_cast<float>(cRight), static_cast<float>(cBot),
                         static_cast<float>(textW) * invTexW, 0.0f, static_cast<float>(bw) * invTexW, static_cast<float>(bh) * invTexH,
                         1, 1.0f, true,
                         filterMode, static_cast<float>(dynBmpTexW_), static_cast<float>(dynBmpTexH_),
                         true, true, static_cast<float>(bw), static_cast<float>(bh));
    }

    // 3. Reconnect native 1px borders across the full width
    uint8_t borderColor = img->pixels[0];
    auto drawBorderRect = [&](float rx0, float ry0, float rx1, float ry1) {
        const float verts[12] = {
            rx0, ry0,  rx1, ry0,  rx1, ry1,
            rx0, ry0,  rx1, ry1,  rx0, ry1
        };
        DrawSolidTriangles(verts, 6, borderColor, true, true);
    };

    ApplyPhysicalScissor(cLeft, cTop, cRight, cBot);
    drawBorderRect(static_cast<float>(cLeft), topY, static_cast<float>(cRight), topY + uiScaleY);
    drawBorderRect(static_cast<float>(cLeft), static_cast<float>(cBot) - 2.0f * uiScaleY,
                   static_cast<float>(cRight), static_cast<float>(cBot) - uiScaleY);
    drawBorderRect(static_cast<float>(cLeft), topY, static_cast<float>(cLeft) + uiScaleX, static_cast<float>(cBot));
    drawBorderRect(static_cast<float>(cRight) - uiScaleX, topY, static_cast<float>(cRight), static_cast<float>(cBot));
    if (textClipRight > cLeft) {
        ApplyPhysicalScissor(cLeft, cTop, textClipRight, cBot);
        float divOffset = static_cast<float>(std::max(1, chatLineHeight) + 3);
        float divY = static_cast<float>(cBot) - divOffset * uiScaleY;
        drawBorderRect(static_cast<float>(cLeft), divY, static_cast<float>(textClipRight), divY + uiScaleY);
    }
}

void GLRenderer::DrawLandscape(int xFp, int yFp, int height, int landIdAndFlags) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || height <= 0) return;
    int landId = landIdAndFlags & 0xFFFF;
    if (landId < 1 || landId >= 4) return;
    LandSlot& slot = lands_[landId];
    if (!slot.img || !slot.tex) return;

    RefreshLandscapeIfDirty(landId);

    int h = std::min(height, slot.height);
    if (h <= 0) return;

    float drawX = static_cast<float>(focusX_) + std::floor(static_cast<float>(xFp) / 65536.0f + 0.5f);
    float drawY = static_cast<float>(focusY_) + std::floor(static_cast<float>(yFp) / 65536.0f + 0.5f);
    bool opaque = (landIdAndFlags & 0x400000) != 0;
    float u1 = static_cast<float>(slot.width) / static_cast<float>(slot.texWidth);
    float v1 = static_cast<float>(h) / static_cast<float>(slot.texHeight);
    bool padded = (slot.texWidth != slot.width || slot.texHeight != slot.height);
    int filterMode = (GetConfig().textureFilter == TextureFilter::Bicubic) ? 1 : 0;

    DrawTexturedQuad(slot.tex,
                     drawX, drawY,
                     drawX + static_cast<float>(slot.width), drawY + static_cast<float>(h),
                     0.0f, 0.0f, u1, v1,
                     3, 1.0f, opaque,
                     filterMode, static_cast<float>(slot.texWidth), static_cast<float>(slot.texHeight),
                     false, false,
                     padded ? static_cast<float>(slot.width) : 0.0f,
                     padded ? static_cast<float>(h) : 0.0f);
}

void GLRenderer::DrawGradient(int y, W2::BitmapImage* gradImg) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !gradImg || !gradImg->pixels) return;
    int gw = gradImg->width;
    int gh = gradImg->height;
    if (gw <= 0 || gh <= 0) return;

    if (cachedGradBmp_ != gradImg || !gradTex_) {
        FlushQuadBatch();
        EnsureGLContextCurrent();
        cachedGradBmp_ = gradImg;
        auto it = trueColorBitmaps_.find(gradImg);
        const bool hasTrue = (it != trueColorBitmaps_.end() &&
                              it->second.width == gw && it->second.height == gh);
        const bool smooth = GetConfig().smoothSkyGradient;
        gradTopColorIdx_ = gradImg->pixels[0];
        gradTopTrueColor_ = 0;

        if (!gradTex_) glGenTextures(1, &gradTex_);
        glBindTexture(GL_TEXTURE_2D, gradTex_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

        if (smooth) {
            int texH = AlignTexDim(gh);
            std::vector<uint32_t> col1d(static_cast<size_t>(texH), 0xFF000000u);
            for (int row = 0; row < gh; ++row) {
                uint32_t sumR = 0, sumG = 0, sumB = 0;
                for (int col = 0; col < gw; ++col) {
                    uint32_t rgba = 0;
                    if (hasTrue) {
                        uint8_t idx = it->second.rawIndices[static_cast<size_t>(row) * gw + col];
                        rgba = it->second.paletteRGBA[idx];
                    } else {
                        uint8_t idx = gradImg->pixels[row * gradImg->strideBytes + col];
                        rgba = basePalette_[idx];
                    }
                    sumR += (rgba & 0xFF);
                    sumG += ((rgba >> 8) & 0xFF);
                    sumB += ((rgba >> 16) & 0xFF);
                }
                uint32_t r = sumR / static_cast<uint32_t>(gw);
                uint32_t g = sumG / static_cast<uint32_t>(gw);
                uint32_t b = sumB / static_cast<uint32_t>(gw);
                col1d[row] = (0xFFu << 24) | (b << 16) | (g << 8) | r;
            }
            for (int row = gh; row < texH; ++row) col1d[row] = col1d[gh - 1];
            if (hasTrue) gradTopTrueColor_ = col1d[0];
            gradTexW_ = 1;
            gradTexH_ = texH;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrapMode_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, col1d.data());
        } else {
            int texW = AlignTexDim(gw);
            int texH = AlignTexDim(gh);
            std::vector<uint32_t> rgbaBuf(static_cast<size_t>(texW) * texH, 0xFF000000u);
            for (int row = 0; row < gh; ++row) {
                for (int col = 0; col < gw; ++col) {
                    uint32_t rgba = 0;
                    if (hasTrue) {
                        uint8_t idx = it->second.rawIndices[static_cast<size_t>(row) * gw + col];
                        rgba = it->second.paletteRGBA[idx];
                    } else {
                        uint8_t idx = gradImg->pixels[row * gradImg->strideBytes + col];
                        rgba = basePalette_[idx];
                    }
                    rgbaBuf[static_cast<size_t>(row) * texW + col] = rgba | 0xFF000000u;
                }
            }
            if (hasTrue) gradTopTrueColor_ = rgbaBuf[0];
            gradTexW_ = texW;
            gradTexH_ = texH;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrapMode_);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW, texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgbaBuf.data());
        }
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    lastGradY0_ = y + focusY_;
    float y0 = static_cast<float>(lastGradY0_);
    float y1 = y0 + static_cast<float>(gh);
    float u1 = GetConfig().smoothSkyGradient ? 1.0f : (static_cast<float>(renderW_) / static_cast<float>(gradTexW_));
    float v1 = static_cast<float>(gh) / static_cast<float>(gradTexH_);

    bool drewUpperSky = false;
    if (largeDebris_ && gradTopColorIdx_ >= 0) {
        if (y0 > 0.0f) {
            const float rw = static_cast<float>(renderW_);
            const float topY1 = y0 + 1.0f;
            const float skyVerts[12] = {
                0.0f, 0.0f,   rw, 0.0f,   rw, topY1,
                0.0f, 0.0f,   rw, topY1,  0.0f, topY1
            };
            DrawSolidTriangles(skyVerts, 6, gradTopColorIdx_, false, false, gradTopTrueColor_);
        }
        drewUpperSky = true;
    }

    DrawTexturedQuad(gradTex_,
                     0.0f, y0, static_cast<float>(renderW_), y1,
                     0.0f, 0.0f, u1, v1,
                     3, 1.0f, true,
                     0, static_cast<float>(gradTexW_), static_cast<float>(gradTexH_));

    gradDrawnThisFrame_ = true;
    skyUpperDrawnThisFrame_ = drewUpperSky;
}

void GLRenderer::DrawFillRect(int x1, int y1, int x2, int y2, int colorIdx) {
    if (IsFrameSuspended()) return;
    if (!initialized_) return;
    int rx0 = focusX_ + x1;
    int ry0 = focusY_ + y1;
    int rx1 = focusX_ + x2;
    int ry1 = focusY_ + y2;
    if (rx1 <= clipX0_ || rx0 >= clipX1_ || ry1 <= clipY0_ || ry0 >= clipY1_) return;

    float fx0 = static_cast<float>(rx0);
    float fy0 = static_cast<float>(ry0);
    float fx1 = static_cast<float>(rx1);
    float fy1 = static_cast<float>(ry1);
    uint32_t overrideColor = 0;
    if (!uiMode_ && colorIdx == gradTopColorIdx_ &&
        rx0 <= clipX0_ && rx1 >= clipX1_ && ry0 <= clipY0_) {
        if (skyUpperDrawnThisFrame_ && ry1 >= lastGradY0_ && ry1 <= lastGradY0_ + 32) {
            return;
        }
        if (gradTopTrueColor_ != 0) {
            overrideColor = gradTopTrueColor_;
            if (ry1 >= lastGradY0_ && ry1 <= lastGradY0_ + 32) {
                fy1 = std::min(fy1, static_cast<float>(lastGradY0_) + 1.0f);
                if (fy1 <= fy0) return;
            }
        }
    }
    const float verts[12] = {
        fx0, fy0,  fx1, fy0,  fx1, fy1,
        fx0, fy0,  fx1, fy1,  fx0, fy1
    };
    DrawSolidTriangles(verts, 6, colorIdx, false, false, overrideColor);
}

void GLRenderer::DrawThickLineSegment(float x1, float y1, float x2, float y2, float halfWidth, int colorIdx) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = std::sqrt(dx * dx + dy * dy);
    float nx = 0.0f, ny = 0.0f;
    if (len < 0.001f) {
        // Draw small square dot
        nx = halfWidth;
        ny = 0.0f;
        x1 -= halfWidth;
        x2 += halfWidth;
    } else {
        nx = (-dy / len) * halfWidth;
        ny = (dx / len) * halfWidth;
    }

    const float verts[12] = {
        x1 + nx, y1 + ny,
        x2 + nx, y2 + ny,
        x2 - nx, y2 - ny,
        x1 + nx, y1 + ny,
        x2 - nx, y2 - ny,
        x1 - nx, y1 - ny
    };
    DrawSolidTriangles(verts, 6, colorIdx);
}

void GLRenderer::DrawLineSingle(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int colorIdx) {
    if (IsFrameSuspended()) return;
    if (!initialized_) return;
    float fx1 = static_cast<float>(focusX_) + static_cast<float>(x1Fp) / 65536.0f + 0.5f;
    float fy1 = static_cast<float>(focusY_) + static_cast<float>(y1Fp) / 65536.0f + 0.5f;
    float fx2 = static_cast<float>(focusX_) + static_cast<float>(x2Fp) / 65536.0f + 0.5f;
    float fy2 = static_cast<float>(focusY_) + static_cast<float>(y2Fp) / 65536.0f + 0.5f;
    DrawThickLineSegment(fx1, fy1, fx2, fy2, 0.75f, colorIdx);
}

void GLRenderer::DrawLineOutlined(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int innerColorIdx, int outlineColorIdx) {
    if (IsFrameSuspended()) return;
    if (!initialized_) return;
    float fx1 = static_cast<float>(focusX_) + static_cast<float>(x1Fp) / 65536.0f + 0.5f;
    float fy1 = static_cast<float>(focusY_) + static_cast<float>(y1Fp) / 65536.0f + 0.5f;
    float fx2 = static_cast<float>(focusX_) + static_cast<float>(x2Fp) / 65536.0f + 0.5f;
    float fy2 = static_cast<float>(focusY_) + static_cast<float>(y2Fp) / 65536.0f + 0.5f;
    // Outer border (matches Worms 2's 4px rope outline), then inner core (2px)
    DrawThickLineSegment(fx1, fy1, fx2, fy2, 2.0f, outlineColorIdx);
    DrawThickLineSegment(fx1, fy1, fx2, fy2, 1.0f, innerColorIdx);
}

void GLRenderer::DrawPolygon(const int* ptsFp, int count, int colorIdx) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !ptsFp || count < 3) return;
    std::vector<float> verts;
    verts.reserve(static_cast<size_t>(count - 2) * 6);
    float x0 = static_cast<float>(focusX_) + static_cast<float>(ptsFp[0]) / 65536.0f;
    float y0 = static_cast<float>(focusY_) + static_cast<float>(ptsFp[1]) / 65536.0f;
    for (int i = 1; i + 1 < count; ++i) {
        float x1 = static_cast<float>(focusX_) + static_cast<float>(ptsFp[2 * i + 0]) / 65536.0f;
        float y1 = static_cast<float>(focusY_) + static_cast<float>(ptsFp[2 * i + 1]) / 65536.0f;
        float x2 = static_cast<float>(focusX_) + static_cast<float>(ptsFp[2 * (i + 1) + 0]) / 65536.0f;
        float y2 = static_cast<float>(focusY_) + static_cast<float>(ptsFp[2 * (i + 1) + 1]) / 65536.0f;
        verts.push_back(x0); verts.push_back(y0);
        verts.push_back(x1); verts.push_back(y1);
        verts.push_back(x2); verts.push_back(y2);
    }
    DrawSolidTriangles(verts.data(), static_cast<int>(verts.size() / 2), colorIdx);
}

bool GLRenderer::Flip() {
    const bool suspended = IsFrameSuspended();
    if (initialized_ && hdc_ && hglrc_ && !suspended) {
        EnsureGLContextCurrent();
        FlushQuadBatch();
        FlushWorldFbo();
        EnsureWaterExtensionDrawn();
        FlushQuadBatch();
        SwapBuffers(hdc_);
    } else {
        quadBatchVerts_.clear();
        quadBatchOpen_ = false;
    }
    worldFboActive_ = false;
    worldFboFlushed_ = false;
    worldTopClipLogical_ = 0;
    worldTopClipPhys_ = 0;
    waterExtensionDrawn_ = false;
    gradDrawnThisFrame_ = false;
    skyUpperDrawnThisFrame_ = false;
    needsFrameClear_ = true;
    ResetFramePresentation();
    return suspended;
}

} // namespace W2Render
