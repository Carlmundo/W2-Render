#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>
#include "config.h"
#include "w2_abi.h"

namespace W2Render {

// Captured 24-bit RGB source data for BitmapImages loaded via load_bitmap
struct TrueColorBitmap {
    int width = 0;
    int height = 0;
    uint32_t paletteRGBA[256] = {};
    std::vector<uint8_t> rawIndices; // width * height raw local palette indices
};

bool IsPresentationSuspended(HWND hwnd);

// Sample once per frame so drawing, presentation and pacing agree even if
// focus changes between the first draw and Flip.
class FramePresentationState {
public:
    bool IsSuspended(HWND hwnd);
    void Reset() { latched_ = false; }
private:
    bool latched_ = false;
    bool suspended_ = false;
};

class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual bool Initialize(HWND hwnd, int renderWidth, int renderHeight) = 0;
    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;
    virtual const char* GetActiveBackendName() const = 0;

    // Window & resolution management
    virtual void SetBaseAspectResolution(int width, int height) = 0;
    virtual void SetLogicalResolution(int width, int height) = 0;
    virtual void SetWaterClamped(bool clamped) = 0;
    virtual void SetWaterFillColor(int colorIdx) = 0;
    virtual int GetWorldPresentHeight() const = 0;
    virtual void OnWindowResized(int clientWidth, int clientHeight) = 0;
    virtual void ToggleWindowedBorderless() = 0;
    virtual DisplayMode GetActiveDisplayMode() const = 0;
    virtual HWND GetHwnd() const = 0;
    virtual int GetRenderWidth() const = 0;
    virtual int GetRenderHeight() const = 0;
    virtual int GetClientWidth() const = 0;
    virtual int GetClientHeight() const = 0;
    virtual void GetPresentRect(int& x, int& y, int& w, int& h) const = 0;

    // Split Zoom UI rendering mode
    virtual void SetUIMode(bool enabled, float uiScaleX = 1.0f, float uiScaleY = 1.0f) = 0;
    virtual bool IsUIMode() const = 0;
    virtual float GetUIScaleX() const = 0;
    virtual float GetUIScaleY() const = 0;

    // Motion interpolation sub-pixel world offset (for World FBO/RT bicubic pass)
    virtual void SetWorldSubpixelOffset(float dx, float dy) = 0;
    virtual bool UsesWorldOffscreenTarget() const = 0;

    // Clip & focus state (mirrors DD_Display)
    virtual void SetFocus(int x, int y) = 0;
    virtual void SetClipRect(int x0, int y0, int x1, int y1) = 0;

    // Palettes & fading
    virtual void SetBasePaletteEntries(int paletteGroup, const W2::ColourPalette* pal) = 0;
    virtual void SetSinglePaletteEntry(int index, uint8_t r, uint8_t g, uint8_t b) = 0;
    virtual void SetFadeState(float fadeBlack, float flashWhite) = 0;
    virtual void RegisterTrueColorBitmap(W2::BitmapImage* bmp, TrueColorBitmap&& data) = 0;
    virtual void UnregisterTrueColorBitmap(W2::BitmapImage* bmp) = 0;

    // Sprites (1..1023)
    virtual bool LoadSpriteFromStream(int paletteGroup, int bankId, int spriteId, void* w2Stream) = 0;
    virtual bool LoadSpriteFromFile(int paletteGroup, int bankId, int spriteId, const char* filename) = 0;
    virtual bool GetSpriteInfo(int spriteId, uint32_t* outSpeed, int* outFlags, int* outFrameCount) const = 0;
    virtual bool DestroySprite(int spriteId) = 0;
    virtual void FlushBank(int bankId) = 0;

    // Landscapes (1..3)
    virtual bool CreateLandscape(int landId, W2::BitmapImage* fgMask, W2::BitmapImage* landImg) = 0;
    virtual void UpdateLandscape(int landId, int x0, int y0, int x1, int y1) = 0;
    virtual bool DestroyLandscape(int landId) = 0;

    // Drawing primitives (called from hooked DD_Display methods)
    virtual void DrawSprite(int xFp, int yFp, int spriteIdAndFlags, int frameFp) = 0;
    virtual void DrawBitmap(int xFp, int yFp, W2::BitmapImage* img, int sx0, int sy0, int sx1, int sy1, int flags) = 0;
    virtual void DrawChatBitmap(W2::BitmapImage* img, int chatTextWidth, int chatLineHeight, float uiScaleX, float uiScaleY) = 0;
    virtual void DrawLandscape(int xFp, int yFp, int height, int landIdAndFlags) = 0;
    virtual void DrawGradient(int y, W2::BitmapImage* gradImg) = 0;
    virtual void DrawFillRect(int x1, int y1, int x2, int y2, int colorIdx) = 0;
    virtual void DrawLineSingle(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int colorIdx) = 0;
    virtual void DrawLineOutlined(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int innerColorIdx, int outlineColorIdx) = 0;
    virtual void DrawPolygon(const int* ptsFp, int count, int colorIdx) = 0;

    // Frame presentation; returns the completed frame's suspended state.
    virtual bool Flip() = 0;

protected:
    bool IsFrameSuspended() { return framePresentation_.IsSuspended(GetHwnd()); }
    void ResetFramePresentation() { framePresentation_.Reset(); }

private:
    FramePresentationState framePresentation_;
};

IRenderer& GetRenderer();
bool InitializeRenderer(HWND hwnd, int renderWidth, int renderHeight);
void InitializeFrameTiming();
void WaitForFrameLimit(bool background = false);
void ResetFrameLimiter();

} // namespace W2Render
