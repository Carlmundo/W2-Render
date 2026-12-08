#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <vector>
#include "config.h"
#include "w2_abi.h"

namespace W2Render {

struct DirtyRect {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;

    int64_t Area() const {
        return static_cast<int64_t>(x1 - x0) * static_cast<int64_t>(y1 - y0);
    }
};

// Coalesces per-crater UpdateLandscape calls across simulation ticks so dense
// multi-cluster explosions upload merged dirty regions once per rendered frame.
class DirtyRectQueue {
public:
    static constexpr int kMaxRects = 8;
    static constexpr int kMergePad = 32;

    void Clear() {
        dirtyAll_ = false;
        rects_.clear();
    }

    void MarkAll() {
        dirtyAll_ = true;
        rects_.clear();
    }

    bool IsDirty() const { return dirtyAll_ || !rects_.empty(); }
    bool IsDirtyAll() const { return dirtyAll_; }
    const std::vector<DirtyRect>& Rects() const { return rects_; }

    void Add(int x0, int y0, int x1, int y1, int width, int height) {
        if (dirtyAll_ || width <= 0 || height <= 0) return;
        x0 = std::clamp(x0, 0, width);
        y0 = std::clamp(y0, 0, height);
        x1 = std::clamp(x1, 0, width);
        y1 = std::clamp(y1, 0, height);
        if (x1 <= x0 || y1 <= y0) return;

        DirtyRect r = { x0, y0, x1, y1 };

        bool merged = true;
        while (merged) {
            merged = false;
            for (size_t i = 0; i < rects_.size(); ++i) {
                const DirtyRect& e = rects_[i];
                if (r.x0 <= e.x1 + kMergePad && r.x1 + kMergePad >= e.x0 &&
                    r.y0 <= e.y1 + kMergePad && r.y1 + kMergePad >= e.y0) {
                    r.x0 = std::min(r.x0, e.x0);
                    r.y0 = std::min(r.y0, e.y0);
                    r.x1 = std::max(r.x1, e.x1);
                    r.y1 = std::max(r.y1, e.y1);
                    rects_[i] = rects_.back();
                    rects_.pop_back();
                    merged = true;
                    break;
                }
            }
        }

        rects_.push_back(r);

        while (static_cast<int>(rects_.size()) > kMaxRects) {
            size_t bestA = 0;
            size_t bestB = 1;
            int64_t bestCost = INT64_MAX;
            for (size_t i = 0; i < rects_.size(); ++i) {
                for (size_t j = i + 1; j < rects_.size(); ++j) {
                    const int ux0 = std::min(rects_[i].x0, rects_[j].x0);
                    const int uy0 = std::min(rects_[i].y0, rects_[j].y0);
                    const int ux1 = std::max(rects_[i].x1, rects_[j].x1);
                    const int uy1 = std::max(rects_[i].y1, rects_[j].y1);
                    const int64_t unionArea = static_cast<int64_t>(ux1 - ux0) * static_cast<int64_t>(uy1 - uy0);
                    const int64_t cost = unionArea - rects_[i].Area() - rects_[j].Area();
                    if (cost < bestCost) {
                        bestCost = cost;
                        bestA = i;
                        bestB = j;
                    }
                }
            }
            rects_[bestA].x0 = std::min(rects_[bestA].x0, rects_[bestB].x0);
            rects_[bestA].y0 = std::min(rects_[bestA].y0, rects_[bestB].y0);
            rects_[bestA].x1 = std::max(rects_[bestA].x1, rects_[bestB].x1);
            rects_[bestA].y1 = std::max(rects_[bestA].y1, rects_[bestB].y1);
            rects_[bestB] = rects_.back();
            rects_.pop_back();
        }

        int64_t totalArea = 0;
        for (const DirtyRect& dr : rects_) {
            totalArea += dr.Area();
        }
        const int64_t fullArea = static_cast<int64_t>(width) * static_cast<int64_t>(height);
        if (totalArea * 10 >= fullArea * 6) {
            MarkAll();
        }
    }

private:
    bool dirtyAll_ = false;
    std::vector<DirtyRect> rects_;
};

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
