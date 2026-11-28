#pragma once
#include <windows.h>
#include <GL/gl.h>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include "config.h"
#include "sprite_loader.h"
#include "w2_abi.h"

namespace W2Render {

// Captured 24-bit RGB source data for BitmapImages loaded via load_bitmap
struct TrueColorBitmap {
    int width = 0;
    int height = 0;
    uint32_t paletteRGBA[256] = {};
    std::vector<uint8_t> rawIndices; // width * height raw local palette indices
};

enum class GLBackend {
    None,
    GL33,
    GL20,
    GL11
};

class GLRenderer {
public:
    static GLRenderer& Instance();

    bool Initialize(HWND hwnd, int renderWidth, int renderHeight);
    void Shutdown();
    bool IsInitialized() const { return initialized_; }
    GLBackend GetActiveBackend() const { return backend_; }
    const char* GetActiveBackendName() const;

    // Window & resolution management
    void SetBaseAspectResolution(int width, int height);
    void SetLogicalResolution(int width, int height);
    void OnWindowResized(int clientWidth, int clientHeight);
    void ToggleWindowedBorderless();
    DisplayMode GetActiveDisplayMode() const { return activeMode_; }
    HWND GetHwnd() const { return hwnd_; }
    int GetRenderWidth() const { return renderW_; }
    int GetRenderHeight() const { return renderH_; }
    int GetClientWidth() const { return clientW_; }
    int GetClientHeight() const { return clientH_; }
    void GetPresentRect(int& x, int& y, int& w, int& h) const {
        x = presentX_; y = presentY_; w = presentW_; h = presentH_;
    }

    // Split Zoom UI rendering mode
    void SetUIMode(bool enabled, float uiScaleX = 1.0f, float uiScaleY = 1.0f);
    bool IsUIMode() const { return uiMode_; }
    float GetUIScaleX() const { return uiScaleX_; }
    float GetUIScaleY() const { return uiScaleY_; }

    // Clip & focus state (mirrors DD_Display)
    void SetFocus(int x, int y);
    void SetClipRect(int x0, int y0, int x1, int y1);

    // Palettes & fading
    void SetBasePaletteEntries(int paletteGroup, const W2::ColourPalette* pal);
    void SetSinglePaletteEntry(int index, uint8_t r, uint8_t g, uint8_t b);
    void SetFadeState(float fadeBlack, float flashWhite);
    void RegisterTrueColorBitmap(W2::BitmapImage* bmp, TrueColorBitmap&& data);
    void UnregisterTrueColorBitmap(W2::BitmapImage* bmp);

    // Sprites (1..1023)
    bool LoadSpriteFromStream(int paletteGroup, int bankId, int spriteId, void* w2Stream);
    bool LoadSpriteFromFile(int paletteGroup, int bankId, int spriteId, const char* filename);
    bool GetSpriteInfo(int spriteId, uint32_t* outSpeed, int* outFlags, int* outFrameCount) const;
    bool DestroySprite(int spriteId);
    void FlushBank(int bankId);

    // Landscapes (1..3)
    bool CreateLandscape(int landId, W2::BitmapImage* landImg);
    void UpdateLandscape(int landId, int x0, int y0, int x1, int y1);
    bool DestroyLandscape(int landId);

    // Drawing primitives (called from hooked DD_Display methods)
    void DrawSprite(int xFp, int yFp, int spriteIdAndFlags, int frameFp);
    void DrawBitmap(int xFp, int yFp, W2::BitmapImage* img, int sx0, int sy0, int sx1, int sy1, int flags);
    void DrawChatBitmap(W2::BitmapImage* img, int chatTextWidth, float uiScaleX, float uiScaleY);
    void DrawLandscape(int xFp, int yFp, int height, int landIdAndFlags);
    void DrawGradient(int y, W2::BitmapImage* gradImg);
    void DrawFillRect(int x1, int y1, int x2, int y2, int colorIdx);
    void DrawLineSingle(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int colorIdx);
    void DrawLineOutlined(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int innerColorIdx, int outlineColorIdx);
    void DrawPolygon(const int* ptsFp, int count, int colorIdx);

    // Frame presentation
    void Flip();

private:
    GLRenderer() = default;

    bool CreateGLContext(HWND hwnd);
    void DestroyGLContext();
    bool CreateShaders(GLBackend targetBackend);
    void DestroyShaders();
    void CreateGeometry();
    void ApplyWindowStyle(DisplayMode mode);
    void UpdatePresentRect();
    void ClearBackbuffer();
    void EnsureFrameStarted();
    void ApplyScissor();
    void ApplyPhysicalScissor(int px0, int py0, int px1, int py1);

    void DrawTexturedQuad(GLuint tex, float x0, float y0, float x1, float y1,
                          float u0, float v0, float u1, float v1,
                          int paletteGroup, float alpha, bool opaqueNoKey,
                          int filterMode, float texW, float texH,
                          bool physicalSpace = false, bool customScissor = false,
                          float clampW = 0.0f, float clampH = 0.0f);
    void DrawSolidTriangles(const float* xyVerts, int vertexCount, int colorIdx,
                            bool physicalSpace = false, bool customScissor = false);
    void DrawThickLineSegment(float x1, float y1, float x2, float y2, float halfWidth, int colorIdx);

    void RefreshLandscapeIfDirty(int landId);
    GLenum GetTextureFilterGL() const;
    int AlignTexDim(int dim) const;
    bool ShouldUseWorldFbo() const;
    bool EnsureWorldFbo();
    void DestroyWorldFbo();
    void BeginWorldFbo();
    void FlushWorldFbo();

    bool initialized_ = false;
    GLBackend backend_ = GLBackend::None;
    bool supportsNPOT_ = true;
    GLenum clampWrapMode_ = GL_CLAMP;
    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;

    DisplayMode activeMode_ = DisplayMode::Borderless;
    bool displayModeChanged_ = false;
    RECT savedWindowRect_ = {};
    bool hasSavedWindowRect_ = false;

    int aspectW_ = 640;
    int aspectH_ = 480;
    int renderW_ = 640;
    int renderH_ = 480;
    int clientW_ = 640;
    int clientH_ = 480;
    int presentX_ = 0;
    int presentY_ = 0;
    int presentW_ = 640;
    int presentH_ = 480;

    bool uiMode_ = false;
    float uiScaleX_ = 1.0f;
    float uiScaleY_ = 1.0f;

    int focusX_ = 320;
    int focusY_ = 240;
    int clipX0_ = 0;
    int clipY0_ = 0;
    int clipX1_ = 640;
    int clipY1_ = 480;

    // Shaders & VAOs
    GLuint texProg_ = 0;
    GLint texLocViewport_ = -1;
    GLint texLocSampler_ = -1;
    GLint texLocAlpha_ = -1;
    GLint texLocFadeBlack_ = -1;
    GLint texLocFlashWhite_ = -1;
    GLint texLocOpaque_ = -1;
    GLint texLocFilterMode_ = -1;
    GLint texLocTexSize_ = -1;
    GLint texLocMaxTexel_ = -1;

    GLuint solidProg_ = 0;
    GLint solidLocViewport_ = -1;
    GLint solidLocColor_ = -1;
    GLint solidLocFadeBlack_ = -1;
    GLint solidLocFlashWhite_ = -1;

    GLuint quadVao_ = 0;
    GLuint quadVbo_ = 0;
    GLuint solidVao_ = 0;
    GLuint solidVbo_ = 0;
    size_t solidVboCapacity_ = 0;

    // Offscreen world FBO for whole-frame 5-tap Catmull-Rom (bicubic) upscaling
    GLuint worldFbo_ = 0;
    GLuint worldTex_ = 0;
    int worldFboW_ = 0;
    int worldFboH_ = 0;
    bool worldFboActive_ = false;
    bool worldFboFlushed_ = false;
    bool needsFrameClear_ = false;

    // Reusable dynamic bitmap texture
    GLuint dynBmpTex_ = 0;
    int dynBmpTexW_ = 0;
    int dynBmpTexH_ = 0;
    std::vector<uint32_t> scratchRGBA_;

    // Gradient cache
    W2::BitmapImage* cachedGradBmp_ = nullptr;
    GLuint gradTex_ = 0;
    int gradTexW_ = 0;
    int gradTexH_ = 0;

    // Palette & fade state
    uint32_t basePalette_[256] = {};
    uint8_t paletteGroup_[256] = {};
    float fadeBlack_ = 0.0f;
    float flashWhite_ = 0.0f;

    // True-color sprites (1..1023)
    std::unique_ptr<TrueColorSprite> sprites_[1024];

    // True-color landscapes (1..3)
    struct LandSlot {
        W2::BitmapImage* img = nullptr;
        int width = 0;
        int height = 0;
        int texWidth = 0;
        int texHeight = 0;
        GLuint tex = 0;
        bool dirtyAll = false;
    };
    LandSlot lands_[4];

    // Captured true-color bitmaps from load_bitmap
    std::unordered_map<W2::BitmapImage*, TrueColorBitmap> trueColorBitmaps_;
};

} // namespace W2Render
