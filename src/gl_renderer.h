#pragma once
#include <windows.h>
#include <GL/gl.h>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include "config.h"
#include "renderer.h"
#include "sprite_loader.h"
#include "w2_abi.h"

namespace W2Render {

enum class GLBackend {
    None,
    GL33,
    GL20,
    GL11
};

class GLRenderer final : public IRenderer {
public:
    static GLRenderer& Instance();

    bool Initialize(HWND hwnd, int renderWidth, int renderHeight) override;
    void Shutdown() override;
    bool IsInitialized() const override { return initialized_; }
    GLBackend GetActiveBackend() const { return backend_; }
    const char* GetActiveBackendName() const override;

    // Window & resolution management
    void SetBaseAspectResolution(int width, int height) override;
    void SetLogicalResolution(int width, int height) override;
    void SetWaterClamped(bool clamped) override { waterClamped_ = clamped; }
    void SetWaterFillColor(int colorIdx) override { waterFillColorIdx_ = colorIdx; }
    int GetWorldPresentHeight() const override;
    void OnWindowResized(int clientWidth, int clientHeight) override;
    void ToggleWindowedBorderless() override;
    DisplayMode GetActiveDisplayMode() const override { return activeMode_; }
    HWND GetHwnd() const override { return hwnd_; }
    int GetRenderWidth() const override { return renderW_; }
    int GetRenderHeight() const override { return renderH_; }
    int GetClientWidth() const override { return clientW_; }
    int GetClientHeight() const override { return clientH_; }
    void GetPresentRect(int& x, int& y, int& w, int& h) const override {
        x = presentX_; y = presentY_; w = presentW_; h = presentH_;
    }

    // Split Zoom UI rendering mode
    void SetUIMode(bool enabled, float uiScaleX = 1.0f, float uiScaleY = 1.0f) override;
    bool IsUIMode() const override { return uiMode_; }
    float GetUIScaleX() const override { return uiScaleX_; }
    float GetUIScaleY() const override { return uiScaleY_; }

    // Motion interpolation sub-pixel world offset
    void SetWorldSubpixelOffset(float dx, float dy) override { worldSubX_ = dx; worldSubY_ = dy; }
    bool UsesWorldOffscreenTarget() const override { return ShouldUseWorldFbo(); }

    // Clip & focus state (mirrors DD_Display)
    void SetFocus(int x, int y) override;
    void SetClipRect(int x0, int y0, int x1, int y1) override;

    // Palettes & fading
    void SetBasePaletteEntries(int paletteGroup, const W2::ColourPalette* pal) override;
    void SetSinglePaletteEntry(int index, uint8_t r, uint8_t g, uint8_t b) override;
    void SetFadeState(float fadeBlack, float flashWhite) override;
    void RegisterTrueColorBitmap(W2::BitmapImage* bmp, TrueColorBitmap&& data) override;
    void UnregisterTrueColorBitmap(W2::BitmapImage* bmp) override;

    // Sprites (1..1023)
    bool LoadSpriteFromStream(int paletteGroup, int bankId, int spriteId, void* w2Stream) override;
    bool LoadSpriteFromFile(int paletteGroup, int bankId, int spriteId, const char* filename) override;
    bool GetSpriteInfo(int spriteId, uint32_t* outSpeed, int* outFlags, int* outFrameCount) const override;
    bool DestroySprite(int spriteId) override;
    void FlushBank(int bankId) override;

    // Landscapes (1..3)
    bool CreateLandscape(int landId, W2::BitmapImage* fgMask, W2::BitmapImage* landImg) override;
    void UpdateLandscape(int landId, int x0, int y0, int x1, int y1) override;
    bool DestroyLandscape(int landId) override;

    // Drawing primitives (called from hooked DD_Display methods)
    void DrawSprite(int xFp, int yFp, int spriteIdAndFlags, int frameFp) override;
    void DrawBitmap(int xFp, int yFp, W2::BitmapImage* img, int sx0, int sy0, int sx1, int sy1, int flags) override;
    void DrawChatBitmap(W2::BitmapImage* img, int chatTextWidth, int chatLineHeight, float uiScaleX, float uiScaleY) override;
    void DrawLandscape(int xFp, int yFp, int height, int landIdAndFlags) override;
    void DrawGradient(int y, W2::BitmapImage* gradImg) override;
    void DrawFillRect(int x1, int y1, int x2, int y2, int colorIdx) override;
    void DrawLineSingle(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int colorIdx) override;
    void DrawLineOutlined(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int innerColorIdx, int outlineColorIdx) override;
    void DrawPolygon(const int* ptsFp, int count, int colorIdx) override;

    // Frame presentation
    bool Flip() override;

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
    bool EnsureFrameStarted();
    void ApplyScissor();
    void ApplyPhysicalScissor(int px0, int py0, int px1, int py1);

    void DrawTexturedQuad(GLuint tex, float x0, float y0, float x1, float y1,
                          float u0, float v0, float u1, float v1,
                          int paletteGroup, float alpha, bool opaqueNoKey,
                          int filterMode, float texW, float texH,
                          bool physicalSpace = false, bool customScissor = false,
                          float clampW = 0.0f, float clampH = 0.0f);
    void DrawSolidTriangles(const float* xyVerts, int vertexCount, int colorIdx,
                            bool physicalSpace = false, bool customScissor = false,
                            uint32_t overrideColor = 0);
    void DrawThickLineSegment(float x1, float y1, float x2, float y2, float halfWidth, int colorIdx);

    struct LandSlot;
    void UploadLandscapeRect(LandSlot& slot, int x0, int y0, int x1, int y1);
    void RefreshLandscapeIfDirty(int landId);
    void FlushQuadBatch();
    void EnsureGLContextCurrent() const;
    GLenum GetTextureFilterGL() const;
    int AlignTexDim(int dim) const;
    bool ShouldUseWorldFbo() const;
    bool EnsureWorldFbo();
    void DestroyWorldFbo();
    void BeginWorldFbo();
    void FlushWorldFbo();
    void EnsureWaterExtensionDrawn();
    float ComputeUIFocusY() const;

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
    size_t quadVboCapacityVerts_ = 0;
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
    int worldTopClipLogical_ = 0;
    int worldTopClipPhys_ = 0;
    bool waterClamped_ = false;
    int waterFillColorIdx_ = -1;
    bool waterExtensionDrawn_ = false;
    bool needsFrameClear_ = false;
    float worldSubX_ = 0.0f;
    float worldSubY_ = 0.0f;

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
    int gradTopColorIdx_ = -1;
    uint32_t gradTopTrueColor_ = 0;
    int lastGradY0_ = 0;
    bool largeDebris_ = false;
    bool gradDrawnThisFrame_ = false;
    bool skyUpperDrawnThisFrame_ = false;

    // Smooth underwater depth-fade texture (1x64 alpha ramp into water fill color)
    GLuint waterFadeTex_ = 0;
    uint32_t waterFadeCachedColor_ = 0;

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
        W2::BitmapImage* fgMask = nullptr;
        int width = 0;
        int height = 0;
        int texWidth = 0;
        int texHeight = 0;
        GLuint tex = 0;
        DirtyRectQueue dirty;
        std::vector<uint32_t> trueColorPixels; // RGBA, width * height (empty if standard 8-bit)
        std::vector<uint8_t> origIndices;      // width * height snapshot of landImg->pixels at creation
        std::vector<uint8_t> origMaskBits;     // fgMask->strideBytes * height snapshot at creation
        int maskStrideBytes = 0;
    };
    LandSlot lands_[4];

    // Batched textured-quad buffer (GL 2.0 / 3.3 path)
    struct GLQuadBatchKey {
        GLuint tex = 0;
        float vpW = 0.0f;
        float vpH = 0.0f;
        float alpha = 1.0f;
        float fadeBlack = 0.0f;
        float flash = 0.0f;
        int effectiveFilter = 0;
        float texW = 0.0f;
        float texH = 0.0f;
        float maxX = -1.0f;
        float maxY = -1.0f;
        bool opaqueNoKey = false;
        bool physicalSpace = false;
        bool customScissor = false;

        bool operator==(const GLQuadBatchKey& o) const {
            return tex == o.tex && vpW == o.vpW && vpH == o.vpH &&
                   alpha == o.alpha && fadeBlack == o.fadeBlack && flash == o.flash &&
                   effectiveFilter == o.effectiveFilter && texW == o.texW && texH == o.texH &&
                   maxX == o.maxX && maxY == o.maxY && opaqueNoKey == o.opaqueNoKey &&
                   physicalSpace == o.physicalSpace && customScissor == o.customScissor;
        }
    };
    std::vector<float> quadBatchVerts_;
    GLQuadBatchKey quadBatchKey_;
    bool quadBatchOpen_ = false;

    // Captured true-color bitmaps from load_bitmap
    std::unordered_map<W2::BitmapImage*, TrueColorBitmap> trueColorBitmaps_;
};

} // namespace W2Render
