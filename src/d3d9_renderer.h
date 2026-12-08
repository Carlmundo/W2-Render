#pragma once
#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include "config.h"
#include "renderer.h"
#include "sprite_loader.h"
#include "w2_abi.h"

namespace W2Render {

class D3D9Renderer final : public IRenderer {
public:
    static D3D9Renderer& Instance();

    bool Initialize(HWND hwnd, int renderWidth, int renderHeight) override;
    void Shutdown() override;
    bool IsInitialized() const override { return initialized_; }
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
    bool UsesWorldOffscreenTarget() const override { return ShouldUseWorldRt(); }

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
    D3D9Renderer() = default;

    bool CreateD3DDevice(HWND hwnd);
    void DestroyD3DDevice();
    bool CreateShaders();
    void DestroyShaders();
    void ApplyWindowStyle(DisplayMode mode);
    void UpdatePresentRect();
    void ReleaseDefaultPoolResources();
    bool ResetDevice();
    bool EnsureFrameStarted();
    void ClearBackbuffer();
    void ApplyScissor();
    void ApplyPhysicalScissor(int px0, int py0, int px1, int py1);

    bool ShouldUseWorldRt() const;
    bool EnsureWorldRt();
    void DestroyWorldRt();
    void BeginWorldRt();
    void FlushWorldRt();
    void EnsureWaterExtensionDrawn();
    float ComputeUIFocusY() const;

    IDirect3DTexture9* CreateGpuTextureFromPixels(int w, int h, const uint32_t* bgraPixels);
    bool EnsureSpriteFrameUploaded(TrueColorSprite& spr, int frameIndex);
    void ReleaseSpriteTextures(TrueColorSprite& spr);
    struct LandSlot;
    void UploadLandscapeRect(LandSlot& slot, int x0, int y0, int x1, int y1,
                             IDirect3DSurface9* srcSurf, IDirect3DSurface9* dstSurf);
    void RefreshLandscapeIfDirty(int landId);
    void FlushQuadBatch();
    void InvalidateStateCache();
    void SetCachedViewport(const D3DVIEWPORT9& vp);
    void SetCachedScissor(bool enabled, const RECT* rect);
    int AlignTexDim(int dim) const;
    D3DTEXTUREFILTERTYPE GetTextureFilterD3D() const;

    void DrawTexturedQuad(IDirect3DTexture9* tex, float x0, float y0, float x1, float y1,
                          float u0, float v0, float u1, float v1,
                          int paletteGroup, float alpha, bool opaqueNoKey,
                          int filterMode, float texW, float texH,
                          bool physicalSpace = false, bool customScissor = false,
                          float clampW = 0.0f, float clampH = 0.0f,
                          bool wrapU = false, bool forceLinear = false, bool forcePoint = false);
    void DrawSolidTriangles(const float* xyVerts, int vertexCount, int colorIdx,
                            bool physicalSpace = false, bool customScissor = false,
                            uint32_t overrideColor = 0);
    void DrawThickLineSegment(float x1, float y1, float x2, float y2, float halfWidth, int colorIdx);

    bool initialized_ = false;
    bool isEx_ = false;
    bool hasPS20_ = false;
    bool hasPS30_ = false;
    bool supportsNPOT_ = true;
    bool deviceLost_ = false;
    bool inScene_ = false;
    bool needsFrameClear_ = false;

    HMODULE d3d9Dll_ = nullptr;
    IDirect3D9* d3d9_ = nullptr;
    IDirect3D9Ex* d3d9Ex_ = nullptr;
    IDirect3DDevice9* device_ = nullptr;
    IDirect3DDevice9Ex* deviceEx_ = nullptr;
    IDirect3DSurface9* backbufferSurf_ = nullptr;

    IDirect3DVertexDeclaration9* vertDecl_ = nullptr;
    IDirect3DVertexShader9* vsQuad20_ = nullptr;
    IDirect3DVertexShader9* vsQuad30_ = nullptr;
    IDirect3DPixelShader9* psDirect_ = nullptr;
    IDirect3DPixelShader9* psLinearAlpha_ = nullptr;
    IDirect3DPixelShader9* psNearestSnap_ = nullptr;
    IDirect3DPixelShader9* psBicubicWorld_ = nullptr;
    IDirect3DPixelShader9* psBicubicOpaque_ = nullptr;
    IDirect3DPixelShader9* psBicubicAlpha_ = nullptr;
    IDirect3DPixelShader9* psSolid_ = nullptr;

    HWND hwnd_ = nullptr;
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

    // Offscreen world render target for whole-frame 5-tap Catmull-Rom bicubic
    IDirect3DTexture9* worldRtTex_ = nullptr;
    IDirect3DSurface9* worldRtSurf_ = nullptr;
    int worldRtW_ = 0;
    int worldRtH_ = 0;
    bool worldRtActive_ = false;
    bool worldRtFlushed_ = false;
    int worldTopClipLogical_ = 0;
    int worldTopClipPhys_ = 0;
    bool waterClamped_ = false;
    int waterFillColorIdx_ = -1;
    bool waterExtensionDrawn_ = false;
    float worldSubX_ = 0.0f;
    float worldSubY_ = 0.0f;

    // Reusable dynamic bitmap textures (SYSTEMMEM + DEFAULT)
    IDirect3DTexture9* dynBmpSysTex_ = nullptr;
    IDirect3DTexture9* dynBmpTex_ = nullptr;
    int dynBmpTexW_ = 0;
    int dynBmpTexH_ = 0;
    std::vector<uint32_t> scratchBGRA_;

    // Sky gradient cache
    W2::BitmapImage* cachedGradBmp_ = nullptr;
    IDirect3DTexture9* gradTex_ = nullptr;
    int gradTexW_ = 0;
    int gradTexH_ = 0;
    int gradTopColorIdx_ = -1;
    uint32_t gradTopTrueColor_ = 0;
    int lastGradY0_ = 0;
    bool largeDebris_ = false;
    bool gradDrawnThisFrame_ = false;
    bool skyUpperDrawnThisFrame_ = false;

    // Smooth underwater depth-fade texture (1x64 alpha ramp into water fill color)
    IDirect3DTexture9* waterFadeTex_ = nullptr;
    uint32_t waterFadeCachedColor_ = 0;

    // Palette & fade state (D3DFMT_A8R8G8B8: 0xAARRGGBB)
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
        IDirect3DTexture9* sysTex = nullptr;
        IDirect3DTexture9* tex = nullptr;
        DirtyRectQueue dirty;
        std::vector<uint32_t> trueColorPixels; // BGRA, width * height (empty if standard 8-bit)
        std::vector<uint8_t> origIndices;      // width * height snapshot of landImg->pixels at creation
        std::vector<uint8_t> origMaskBits;     // fgMask->strideBytes * height snapshot at creation
        int maskStrideBytes = 0;
    };
    LandSlot lands_[4];

    // Batched textured-quad vertex buffer & state cache (SM 2.0 / 3.0 path)
    struct BatchVert {
        float x, y;
        float u, v;
    };
    struct QuadBatchKey {
        IDirect3DTexture9* tex = nullptr;
        IDirect3DVertexShader9* vs = nullptr;
        IDirect3DPixelShader9* ps = nullptr;
        D3DTEXTUREFILTERTYPE sampFilt = D3DTEXF_POINT;
        D3DTEXTUREADDRESS addrU = D3DTADDRESS_CLAMP;
        float vpW = 0.0f;
        float vpH = 0.0f;
        float alpha = 1.0f;
        float fadeBlack = 0.0f;
        float flash = 0.0f;
        float texW = 0.0f;
        float texH = 0.0f;
        float minU = 0.0f;
        float minV = 0.0f;
        float maxU = 1.0f;
        float maxV = 1.0f;
        bool opaqueNoKey = false;
        bool physicalSpace = false;
        bool customScissor = false;

        bool operator==(const QuadBatchKey& o) const {
            return tex == o.tex && vs == o.vs && ps == o.ps &&
                   sampFilt == o.sampFilt && addrU == o.addrU &&
                   vpW == o.vpW && vpH == o.vpH &&
                   alpha == o.alpha && fadeBlack == o.fadeBlack && flash == o.flash &&
                   texW == o.texW && texH == o.texH &&
                   minU == o.minU && minV == o.minV && maxU == o.maxU && maxV == o.maxV &&
                   opaqueNoKey == o.opaqueNoKey && physicalSpace == o.physicalSpace &&
                   customScissor == o.customScissor;
        }
    };
    std::vector<BatchVert> quadBatchVerts_;
    QuadBatchKey quadBatchKey_;
    bool quadBatchOpen_ = false;
    std::vector<BatchVert> solidPosUvVerts_;

    // Lightweight D3D9 pipeline state cache
    bool vpCacheValid_ = false;
    D3DVIEWPORT9 cachedVp_ = {};
    bool scissorCacheValid_ = false;
    bool cachedScissorEnabled_ = false;
    RECT cachedScissorRect_ = {};
    IDirect3DTexture9* cachedTex_ = nullptr;
    D3DTEXTUREFILTERTYPE cachedFilt_ = D3DTEXF_NONE;
    D3DTEXTUREADDRESS cachedAddrU_ = static_cast<D3DTEXTUREADDRESS>(0);
    bool cachedSamplerInit_ = false;
    IDirect3DVertexShader9* cachedVS_ = nullptr;
    IDirect3DPixelShader9* cachedPS_ = nullptr;
    bool cachedDeclSet_ = false;
    bool cachedBlendEnabled_ = false;
    bool cachedBlendValid_ = false;
    float cachedVsConst_[4] = {};
    float cachedPsParams_[4] = {};
    float cachedPsTexSz_[4] = {};
    float cachedPsClamp_[4] = {};
    bool cachedVsConstValid_ = false;
    bool cachedPsParamsValid_ = false;
    bool cachedPsTexSzValid_ = false;
    bool cachedPsClampValid_ = false;

    // Captured true-color bitmaps from load_bitmap
    std::unordered_map<W2::BitmapImage*, TrueColorBitmap> trueColorBitmaps_;
};

} // namespace W2Render
