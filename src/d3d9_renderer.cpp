#include "d3d9_renderer.h"
#include "d3d9_shaders.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace W2Render {

namespace {

template <typename T>
inline void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

int NextPow2Int(int v) {
    int p = 1;
    while (p < v && p < 16384) p <<= 1;
    return p;
}

inline uint32_t RgbaToBgra(uint32_t rgba) {
    return (rgba & 0xFF00FF00u) |
           ((rgba & 0x000000FFu) << 16) |
           ((rgba & 0x00FF0000u) >> 16);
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

struct PosUvVert {
    float x, y;
    float u, v;
};

struct RhwVert {
    float x, y, z, rhw;
    D3DCOLOR color;
    float u, v;
};

constexpr DWORD kRhwFvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

using Direct3DCreate9Fn   = IDirect3D9* (WINAPI*)(UINT);
using Direct3DCreate9ExFn = HRESULT (WINAPI*)(UINT, IDirect3D9Ex**);

} // namespace

D3D9Renderer& D3D9Renderer::Instance() {
    static D3D9Renderer inst;
    return inst;
}

const char* D3D9Renderer::GetActiveBackendName() const {
    if (isEx_) {
        if (hasPS30_) return "Direct3D 9Ex (SM 3.0)";
        if (hasPS20_) return "Direct3D 9Ex (SM 2.0)";
        return "Direct3D 9Ex (Fixed-Function)";
    }
    if (hasPS30_) return "Direct3D 9 (SM 3.0)";
    if (hasPS20_) return "Direct3D 9 (SM 2.0)";
    return "Direct3D 9 (Fixed-Function)";
}

int D3D9Renderer::AlignTexDim(int dim) const {
    if (dim <= 0) return 1;
    return supportsNPOT_ ? dim : NextPow2Int(dim);
}

D3DTEXTUREFILTERTYPE D3D9Renderer::GetTextureFilterD3D() const {
    return (GetConfig().textureFilter == TextureFilter::Nearest) ? D3DTEXF_POINT : D3DTEXF_LINEAR;
}

bool D3D9Renderer::Initialize(HWND hwnd, int renderWidth, int renderHeight) {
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
    deviceLost_ = false;
    inScene_ = false;
    needsFrameClear_ = true;
    quadBatchVerts_.reserve(1024 * 6);

    std::memset(basePalette_, 0, sizeof(basePalette_));
    std::memset(paletteGroup_, 1, sizeof(paletteGroup_));
    fadeBlack_ = 0.0f;
    flashWhite_ = 0.0f;

    activeMode_ = GetConfig().displayMode;
    ApplyWindowStyle(activeMode_);

    if (!CreateD3DDevice(hwnd_)) {
        Log("ERROR: CreateD3DDevice failed.");
        return false;
    }

    CreateShaders();

    UpdatePresentRect();
    ClearBackbuffer();
    if (device_) {
        device_->Present(nullptr, nullptr, nullptr, nullptr);
        needsFrameClear_ = true;
    }

    initialized_ = true;
    D3DADAPTER_IDENTIFIER9 ident = {};
    if (d3d9_ && SUCCEEDED(d3d9_->GetAdapterIdentifier(D3DADAPTER_DEFAULT, 0, &ident))) {
        Log("Direct3D 9 renderer ready [%s]: %s | NPOT=%d | Render=%dx%d Client=%dx%d Present=%dx%d",
            GetActiveBackendName(), ident.Description, supportsNPOT_ ? 1 : 0,
            renderW_, renderH_, clientW_, clientH_, presentW_, presentH_);
    } else {
        Log("Direct3D 9 renderer ready [%s]: NPOT=%d | Render=%dx%d Client=%dx%d Present=%dx%d",
            GetActiveBackendName(), supportsNPOT_ ? 1 : 0,
            renderW_, renderH_, clientW_, clientH_, presentW_, presentH_);
    }
    return true;
}

void D3D9Renderer::Shutdown() {
    if (!initialized_) return;

    quadBatchVerts_.clear();
    quadBatchOpen_ = false;
    if (inScene_ && device_) {
        if (cachedTex_) {
            device_->SetTexture(0, nullptr);
            cachedTex_ = nullptr;
        }
        device_->EndScene();
        inScene_ = false;
    }
    InvalidateStateCache();

    for (int i = 0; i < 1024; ++i) {
        if (sprites_[i]) {
            ReleaseSpriteTextures(*sprites_[i]);
            sprites_[i].reset();
        }
    }
    for (int i = 0; i < 4; ++i) {
        SafeRelease(lands_[i].tex);
        SafeRelease(lands_[i].sysTex);
        lands_[i] = LandSlot{};
    }
    SafeRelease(gradTex_);
    SafeRelease(waterFadeTex_);
    waterFadeCachedColor_ = 0;
    SafeRelease(dynBmpTex_);
    SafeRelease(dynBmpSysTex_);
    dynBmpTexW_ = 0;
    dynBmpTexH_ = 0;

    DestroyWorldRt();
    DestroyShaders();
    DestroyD3DDevice();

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
    Log("Direct3D 9 renderer shut down cleanly.");
}

bool D3D9Renderer::CreateD3DDevice(HWND hwnd) {
    d3d9Dll_ = LoadLibraryA("d3d9.dll");
    if (!d3d9Dll_) {
        Log("Failed to load d3d9.dll (err=%lu)", GetLastError());
        return false;
    }

    isEx_ = false;
    auto create9Ex = reinterpret_cast<Direct3DCreate9ExFn>(GetProcAddress(d3d9Dll_, "Direct3DCreate9Ex"));
    if (create9Ex && SUCCEEDED(create9Ex(D3D_SDK_VERSION, &d3d9Ex_)) && d3d9Ex_) {
        d3d9_ = d3d9Ex_;
        d3d9_->AddRef();
        isEx_ = true;
    } else {
        auto create9 = reinterpret_cast<Direct3DCreate9Fn>(GetProcAddress(d3d9Dll_, "Direct3DCreate9"));
        if (!create9) {
            Log("Direct3DCreate9 not found in d3d9.dll");
            DestroyD3DDevice();
            return false;
        }
        d3d9_ = create9(D3D_SDK_VERSION);
        if (!d3d9_) {
            Log("Direct3DCreate9 returned null");
            DestroyD3DDevice();
            return false;
        }
    }

    D3DCAPS9 caps = {};
    if (FAILED(d3d9_->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps))) {
        Log("Direct3D 9 GetDeviceCaps(HAL) failed");
        DestroyD3DDevice();
        return false;
    }

    supportsNPOT_ = ((caps.TextureCaps & D3DPTEXTURECAPS_POW2) == 0);
    hasPS20_ = (caps.PixelShaderVersion >= D3DPS_VERSION(2, 0)) &&
               (caps.VertexShaderVersion >= D3DVS_VERSION(2, 0));
    hasPS30_ = (caps.PixelShaderVersion >= D3DPS_VERSION(3, 0)) &&
               (caps.VertexShaderVersion >= D3DVS_VERSION(3, 0));

    DWORD vpFlags = ((caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) != 0)
                        ? D3DCREATE_HARDWARE_VERTEXPROCESSING
                        : D3DCREATE_SOFTWARE_VERTEXPROCESSING;
    // Preserve x87 FPU precision for Worms 2 physics & online sync safety
    vpFlags |= D3DCREATE_FPU_PRESERVE;

    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferCount = 1;
    pp.BackBufferWidth = static_cast<UINT>(std::max(1, clientW_));
    pp.BackBufferHeight = static_cast<UINT>(std::max(1, clientH_));
    pp.hDeviceWindow = hwnd;
    pp.PresentationInterval = GetConfig().vsync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;

    HRESULT hr = E_FAIL;
    if (isEx_ && d3d9Ex_) {
        hr = d3d9Ex_->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, vpFlags, &pp, nullptr, &deviceEx_);
        if (SUCCEEDED(hr) && deviceEx_) {
            device_ = deviceEx_;
            device_->AddRef();
        } else {
            // Fall back to standard IDirect3D9 device creation
            isEx_ = false;
            hr = d3d9_->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, vpFlags, &pp, &device_);
        }
    } else {
        hr = d3d9_->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, vpFlags, &pp, &device_);
    }

    if (FAILED(hr) && (vpFlags & D3DCREATE_HARDWARE_VERTEXPROCESSING)) {
        DWORD swFlags = D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE;
        if (isEx_ && d3d9Ex_) {
            hr = d3d9Ex_->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, swFlags, &pp, nullptr, &deviceEx_);
            if (SUCCEEDED(hr) && deviceEx_) {
                device_ = deviceEx_;
                device_->AddRef();
            }
        } else {
            hr = d3d9_->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, swFlags, &pp, &device_);
        }
    }

    if (FAILED(hr) || !device_) {
        Log("Direct3D 9 CreateDevice failed (hr=0x%08lX)", static_cast<unsigned long>(hr));
        DestroyD3DDevice();
        return false;
    }

    device_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbufferSurf_);
    device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    device_->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device_->SetRenderState(D3DRS_LIGHTING, FALSE);
    device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    return true;
}

void D3D9Renderer::DestroyD3DDevice() {
    SafeRelease(backbufferSurf_);
    SafeRelease(device_);
    SafeRelease(deviceEx_);
    SafeRelease(d3d9_);
    SafeRelease(d3d9Ex_);
    if (d3d9Dll_) {
        FreeLibrary(d3d9Dll_);
        d3d9Dll_ = nullptr;
    }
    isEx_ = false;
}

bool D3D9Renderer::CreateShaders() {
    if (!device_ || !hasPS20_) return false;

    static const D3DVERTEXELEMENT9 kDecl[] = {
        { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };

    if (FAILED(device_->CreateVertexDeclaration(kDecl, &vertDecl_))) {
        hasPS20_ = false;
        hasPS30_ = false;
        return false;
    }

    auto makeVS = [&](const BYTE* code, IDirect3DVertexShader9** out) -> bool {
        return SUCCEEDED(device_->CreateVertexShader(reinterpret_cast<const DWORD*>(code), out)) && *out != nullptr;
    };
    auto makePS = [&](const BYTE* code, IDirect3DPixelShader9** out) -> bool {
        return SUCCEEDED(device_->CreatePixelShader(reinterpret_cast<const DWORD*>(code), out)) && *out != nullptr;
    };

    bool ok20 = makeVS(kD3D9_vs_quad_20, &vsQuad20_) &&
                makePS(kD3D9_ps_direct, &psDirect_) &&
                makePS(kD3D9_ps_linear_alpha, &psLinearAlpha_) &&
                makePS(kD3D9_ps_nearest_snap, &psNearestSnap_) &&
                makePS(kD3D9_ps_bicubic_world, &psBicubicWorld_) &&
                makePS(kD3D9_ps_solid, &psSolid_);
    if (!ok20) {
        Log("Direct3D 9 SM 2.0 shader creation failed; falling back to fixed-function.");
        DestroyShaders();
        hasPS20_ = false;
        hasPS30_ = false;
        return false;
    }

    if (hasPS30_) {
        bool ok30 = makeVS(kD3D9_vs_quad_30, &vsQuad30_) &&
                    makePS(kD3D9_ps_bicubic_opaque, &psBicubicOpaque_) &&
                    makePS(kD3D9_ps_bicubic_alpha, &psBicubicAlpha_);
        if (!ok30) {
            SafeRelease(vsQuad30_);
            SafeRelease(psBicubicOpaque_);
            SafeRelease(psBicubicAlpha_);
            hasPS30_ = false;
        }
    }
    return true;
}

void D3D9Renderer::DestroyShaders() {
    SafeRelease(vertDecl_);
    SafeRelease(vsQuad20_);
    SafeRelease(vsQuad30_);
    SafeRelease(psDirect_);
    SafeRelease(psLinearAlpha_);
    SafeRelease(psNearestSnap_);
    SafeRelease(psBicubicWorld_);
    SafeRelease(psBicubicOpaque_);
    SafeRelease(psBicubicAlpha_);
    SafeRelease(psSolid_);
}

void D3D9Renderer::ApplyWindowStyle(DisplayMode mode) {
    if (!hwnd_) return;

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

void D3D9Renderer::ReleaseDefaultPoolResources() {
    quadBatchVerts_.clear();
    quadBatchOpen_ = false;
    InvalidateStateCache();
    if (device_) {
        device_->SetTexture(0, nullptr);
        if (backbufferSurf_) {
            device_->SetRenderTarget(0, backbufferSurf_);
        }
    }
    DestroyWorldRt();
    SafeRelease(backbufferSurf_);
    SafeRelease(gradTex_);
    cachedGradBmp_ = nullptr;
    SafeRelease(waterFadeTex_);
    waterFadeCachedColor_ = 0;
    SafeRelease(dynBmpTex_);

    for (int i = 1; i < 4; ++i) {
        SafeRelease(lands_[i].tex);
        if (lands_[i].img) lands_[i].dirty.MarkAll();
    }
    for (int i = 0; i < 1024; ++i) {
        if (sprites_[i]) {
            ReleaseSpriteTextures(*sprites_[i]);
        }
    }
}

bool D3D9Renderer::ResetDevice() {
    if (!device_ || !hwnd_ || clientW_ <= 0 || clientH_ <= 0) return false;

    if (inScene_) {
        device_->EndScene();
        inScene_ = false;
    }

    ReleaseDefaultPoolResources();

    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferCount = 1;
    pp.BackBufferWidth = static_cast<UINT>(std::max(1, clientW_));
    pp.BackBufferHeight = static_cast<UINT>(std::max(1, clientH_));
    pp.hDeviceWindow = hwnd_;
    pp.PresentationInterval = GetConfig().vsync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;

    HRESULT hr = (isEx_ && deviceEx_)
                     ? deviceEx_->ResetEx(&pp, nullptr)
                     : device_->Reset(&pp);
    if (FAILED(hr)) {
        deviceLost_ = true;
        return false;
    }

    device_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbufferSurf_);
    device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    device_->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device_->SetRenderState(D3DRS_LIGHTING, FALSE);
    device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

    deviceLost_ = false;
    worldRtActive_ = false;
    worldRtFlushed_ = false;
    worldTopClipLogical_ = 0;
    worldTopClipPhys_ = 0;
    waterExtensionDrawn_ = false;
    gradDrawnThisFrame_ = false;
    skyUpperDrawnThisFrame_ = false;
    needsFrameClear_ = true;
    return true;
}

void D3D9Renderer::ToggleWindowedBorderless() {
    if (!initialized_ || !hwnd_) return;
    if (activeMode_ == DisplayMode::Windowed) {
        GetWindowRect(hwnd_, &savedWindowRect_);
        hasSavedWindowRect_ = true;
        ApplyWindowStyle(DisplayMode::Borderless);
    } else {
        ApplyWindowStyle(DisplayMode::Windowed);
    }
    UpdatePresentRect();
    ResetDevice();
    Log("Toggled display mode -> %s (Client=%dx%d Present=%dx%d)",
        activeMode_ == DisplayMode::Windowed ? "windowed" : "borderless",
        clientW_, clientH_, presentW_, presentH_);
}

void D3D9Renderer::SetBaseAspectResolution(int width, int height) {
    aspectW_ = std::max(width, 160);
    aspectH_ = std::max(height, 100);
    if (initialized_) {
        UpdatePresentRect();
        needsFrameClear_ = true;
    }
}

void D3D9Renderer::SetLogicalResolution(int width, int height) {
    renderW_ = std::max(width, 160);
    renderH_ = std::max(height, 100);
    if (aspectW_ <= 0 || aspectH_ <= 0) {
        aspectW_ = renderW_;
        aspectH_ = renderH_;
    }
}

int D3D9Renderer::GetWorldPresentHeight() const {
    if (!waterClamped_ || presentW_ <= 0 || presentH_ <= 0 || renderW_ <= 0 || renderH_ <= 0) {
        return presentH_;
    }
    double scaleX = static_cast<double>(presentW_) / static_cast<double>(renderW_);
    int h = static_cast<int>(std::lround(static_cast<double>(renderH_) * scaleX));
    return std::clamp(h, 1, presentH_);
}

float D3D9Renderer::ComputeUIFocusY() const {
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

void D3D9Renderer::EnsureWaterExtensionDrawn() {
    if (IsFrameSuspended()) return;
    if (waterExtensionDrawn_ || !initialized_ || !device_) return;
    int wph = GetWorldPresentHeight();
    if (wph >= presentH_ || waterFillColorIdx_ < 0 || presentW_ <= 0) return;
    waterExtensionDrawn_ = true;

    // 1. Soft underwater depth-fade strip right above wph so sinking objects dissolve smoothly
    int colorIdx = waterFillColorIdx_ & 0xFF;
    uint32_t waterRgb = basePalette_[colorIdx] & 0x00FFFFFFu;
    if (wph > worldTopClipPhys_ && renderW_ > 0) {
        constexpr int kFadeTexH = 64;
        if (!waterFadeTex_ || waterFadeCachedColor_ != waterRgb) {
            FlushQuadBatch();
            if (cachedTex_ == waterFadeTex_) {
                device_->SetTexture(0, nullptr);
                cachedTex_ = nullptr;
            }
            SafeRelease(waterFadeTex_);
            uint32_t pixels[kFadeTexH];
            for (int i = 0; i < kFadeTexH; ++i) {
                float t = static_cast<float>(i) / static_cast<float>(kFadeTexH - 1);
                float smooth = t * t * (3.0f - 2.0f * t);
                uint32_t a = static_cast<uint32_t>(std::lround(smooth * 255.0f));
                pixels[i] = (a << 24) | waterRgb;
            }
            waterFadeTex_ = CreateGpuTextureFromPixels(1, kFadeTexH, pixels);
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
                                 true, true, 0.0f, 0.0f,
                                 false, true, false);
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

void D3D9Renderer::SetUIMode(bool enabled, float uiScaleX, float uiScaleY) {
    if (enabled != uiMode_) {
        FlushQuadBatch();
    }
    if (enabled && !IsFrameSuspended()) {
        if (worldRtActive_) {
            FlushWorldRt();
        }
        EnsureWaterExtensionDrawn();
    }
    uiMode_ = enabled;
    uiScaleX_ = (uiScaleX > 0.05f) ? uiScaleX : 1.0f;
    uiScaleY_ = (uiScaleY > 0.05f) ? uiScaleY : 1.0f;
}

void D3D9Renderer::OnWindowResized(int clientWidth, int clientHeight) {
    if (clientWidth <= 0 || clientHeight <= 0) return;
    if (clientWidth == clientW_ && clientHeight == clientH_) return;
    clientW_ = clientWidth;
    clientH_ = clientHeight;
    if (initialized_) {
        UpdatePresentRect();
        ResetDevice();
    }
}

void D3D9Renderer::UpdatePresentRect() {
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

bool D3D9Renderer::ShouldUseWorldRt() const {
    return GetConfig().textureFilter == TextureFilter::Bicubic &&
           hasPS20_ &&
           psBicubicWorld_ != nullptr &&
           supportsNPOT_ &&
           renderW_ > 0 && renderH_ > 0 &&
           presentW_ > 0 && presentH_ > 0 &&
           (renderW_ != presentW_ || renderH_ != GetWorldPresentHeight());
}

bool D3D9Renderer::EnsureWorldRt() {
    if (!device_ || renderW_ <= 0 || renderH_ <= 0) return false;
    if (worldRtTex_ && worldRtSurf_ && worldRtW_ == renderW_ && worldRtH_ == renderH_) {
        return true;
    }

    DestroyWorldRt();

    HRESULT hr = device_->CreateTexture(
        static_cast<UINT>(renderW_), static_cast<UINT>(renderH_), 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT,
        &worldRtTex_, nullptr);
    if (FAILED(hr) || !worldRtTex_) {
        DestroyWorldRt();
        return false;
    }
    if (FAILED(worldRtTex_->GetSurfaceLevel(0, &worldRtSurf_)) || !worldRtSurf_) {
        DestroyWorldRt();
        return false;
    }

    worldRtW_ = renderW_;
    worldRtH_ = renderH_;
    return true;
}

void D3D9Renderer::DestroyWorldRt() {
    if (worldRtActive_ && device_ && backbufferSurf_) {
        device_->SetRenderTarget(0, backbufferSurf_);
    }
    SafeRelease(worldRtSurf_);
    SafeRelease(worldRtTex_);
    worldRtW_ = 0;
    worldRtH_ = 0;
    worldRtActive_ = false;
    worldRtFlushed_ = false;
}

void D3D9Renderer::BeginWorldRt() {
    if (IsFrameSuspended()) return;
    if (worldRtActive_ || worldRtFlushed_ || !ShouldUseWorldRt()) return;
    if (!EnsureWorldRt() || !backbufferSurf_) return;

    FlushQuadBatch();
    if (cachedTex_) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }
    if (FAILED(device_->SetRenderTarget(0, worldRtSurf_))) return;
    InvalidateStateCache();
    SetCachedScissor(false, nullptr);
    D3DVIEWPORT9 vp = { 0, 0, static_cast<DWORD>(worldRtW_), static_cast<DWORD>(worldRtH_), 0.0f, 1.0f };
    SetCachedViewport(vp);
    device_->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
    worldRtActive_ = true;
}

void D3D9Renderer::FlushWorldRt() {
    if (IsFrameSuspended()) return;
    if (!worldRtActive_) return;
    FlushQuadBatch();
    worldRtActive_ = false;
    worldRtFlushed_ = true;

    if (!device_ || !backbufferSurf_) return;
    if (cachedTex_) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }
    device_->SetRenderTarget(0, backbufferSurf_);
    InvalidateStateCache();
    if (!worldRtTex_ || presentW_ <= 0 || presentH_ <= 0) return;
    int wph = GetWorldPresentHeight();
    if (worldTopClipPhys_ >= wph) return;

    if (worldTopClipPhys_ > 0 || wph < presentH_) {
        ApplyPhysicalScissor(0, worldTopClipPhys_, presentW_, wph);
    } else {
        SetCachedScissor(false, nullptr);
    }
    D3DVIEWPORT9 vp = {
        static_cast<DWORD>(presentX_), static_cast<DWORD>(presentY_),
        static_cast<DWORD>(presentW_), static_cast<DWORD>(presentH_),
        0.0f, 1.0f
    };
    SetCachedViewport(vp);

    float pw = static_cast<float>(presentW_);
    float ph = static_cast<float>(presentH_);
    float quadH = static_cast<float>(wph);
    const float vsConst[4] = { 2.0f / pw, -2.0f / ph, -1.0f - 1.0f / pw, 1.0f + 1.0f / ph };
    const float psTexSz[4] = {
        static_cast<float>(worldRtW_), static_cast<float>(worldRtH_),
        1.0f / static_cast<float>(worldRtW_), 1.0f / static_cast<float>(worldRtH_)
    };

    device_->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device_->SetVertexDeclaration(vertDecl_);
    device_->SetVertexShader(vsQuad20_);
    device_->SetVertexShaderConstantF(0, vsConst, 1);
    device_->SetPixelShader(psBicubicWorld_);
    device_->SetPixelShaderConstantF(1, psTexSz, 1);
    device_->SetTexture(0, worldRtTex_);
    device_->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device_->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    device_->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device_->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device_->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

    float du = (worldRtW_ > 0) ? (worldSubX_ / static_cast<float>(worldRtW_)) : 0.0f;
    float dv = (worldRtH_ > 0) ? (worldSubY_ / static_cast<float>(worldRtH_)) : 0.0f;
    float u0 = du;
    float u1 = 1.0f + du;
    float v0 = dv;
    float v1 = 1.0f + dv;
    const PosUvVert verts[6] = {
        { 0.0f, 0.0f,  u0, v0 },
        { pw,   0.0f,  u1, v0 },
        { pw,   quadH, u1, v1 },
        { 0.0f, 0.0f,  u0, v0 },
        { pw,   quadH, u1, v1 },
        { 0.0f, quadH, u0, v1 },
    };
    device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, verts, sizeof(PosUvVert));
    device_->SetTexture(0, nullptr);
    device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    InvalidateStateCache();
}

void D3D9Renderer::ClearBackbuffer() {
    if (IsFrameSuspended()) return;
    if (!device_ || !backbufferSurf_ || clientW_ <= 0 || clientH_ <= 0) return;
    FlushQuadBatch();
    if (cachedTex_) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }
    device_->SetRenderTarget(0, backbufferSurf_);
    InvalidateStateCache();
    worldRtActive_ = false;
    worldRtFlushed_ = false;
    worldTopClipLogical_ = 0;
    worldTopClipPhys_ = 0;
    waterExtensionDrawn_ = false;
    gradDrawnThisFrame_ = false;
    skyUpperDrawnThisFrame_ = false;
    needsFrameClear_ = false;
    SetCachedScissor(false, nullptr);
    D3DVIEWPORT9 vp = { 0, 0, static_cast<DWORD>(clientW_), static_cast<DWORD>(clientH_), 0.0f, 1.0f };
    SetCachedViewport(vp);
    device_->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
}

bool D3D9Renderer::EnsureFrameStarted() {
    if (!initialized_ || !device_ || IsFrameSuspended()) return false;

    if (deviceLost_) {
        HRESULT hr = isEx_ ? S_OK : device_->TestCooperativeLevel();
        if (hr == D3DERR_DEVICELOST) {
            return false;
        }
        if (hr == D3DERR_DEVICENOTRESET || isEx_) {
            if (!ResetDevice()) return false;
        }
    }

    if (needsFrameClear_) {
        ClearBackbuffer();
    }

    if (!inScene_) {
        if (FAILED(device_->BeginScene())) return false;
        inScene_ = true;
        InvalidateStateCache();
    }
    return true;
}

void D3D9Renderer::SetFocus(int x, int y) {
    focusX_ = x;
    focusY_ = y;
}

void D3D9Renderer::SetClipRect(int x0, int y0, int x1, int y1) {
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

void D3D9Renderer::InvalidateStateCache() {
    vpCacheValid_ = false;
    scissorCacheValid_ = false;
    cachedTex_ = nullptr;
    cachedFilt_ = D3DTEXF_NONE;
    cachedAddrU_ = static_cast<D3DTEXTUREADDRESS>(0);
    cachedSamplerInit_ = false;
    cachedVS_ = nullptr;
    cachedPS_ = nullptr;
    cachedDeclSet_ = false;
    cachedBlendValid_ = false;
    cachedVsConstValid_ = false;
    cachedPsParamsValid_ = false;
    cachedPsTexSzValid_ = false;
    cachedPsClampValid_ = false;
}

void D3D9Renderer::SetCachedViewport(const D3DVIEWPORT9& vp) {
    if (!device_) return;
    if (!vpCacheValid_ ||
        cachedVp_.X != vp.X || cachedVp_.Y != vp.Y ||
        cachedVp_.Width != vp.Width || cachedVp_.Height != vp.Height) {
        device_->SetViewport(&vp);
        cachedVp_ = vp;
        vpCacheValid_ = true;
    }
}

void D3D9Renderer::SetCachedScissor(bool enabled, const RECT* rect) {
    if (!device_) return;
    if (!scissorCacheValid_ || cachedScissorEnabled_ != enabled) {
        device_->SetRenderState(D3DRS_SCISSORTESTENABLE, enabled ? TRUE : FALSE);
        cachedScissorEnabled_ = enabled;
    }
    if (enabled && rect) {
        if (!scissorCacheValid_ ||
            cachedScissorRect_.left != rect->left || cachedScissorRect_.top != rect->top ||
            cachedScissorRect_.right != rect->right || cachedScissorRect_.bottom != rect->bottom) {
            device_->SetScissorRect(rect);
            cachedScissorRect_ = *rect;
        }
    }
    scissorCacheValid_ = true;
}

void D3D9Renderer::ApplyPhysicalScissor(int px0, int py0, int px1, int py1) {
    if (!device_) return;
    FlushQuadBatch();
    px0 = std::clamp(px0, 0, presentW_);
    px1 = std::clamp(px1, 0, presentW_);
    py0 = std::clamp(py0, 0, presentH_);
    py1 = std::clamp(py1, 0, presentH_);

    RECT r;
    r.left   = presentX_ + px0;
    r.top    = presentY_ + py0;
    r.right  = presentX_ + std::max(px0, px1);
    r.bottom = presentY_ + std::max(py0, py1);

    SetCachedScissor(true, &r);
}

void D3D9Renderer::ApplyScissor() {
    if (!device_) return;
    if (worldRtActive_) {
        // When a chat bar is active, let world draws populate rows above the chat seam inside the offscreen RT
        // so 5-tap bicubic filtering and sub-pixel interpolation sample real world pixels instead of black.
        // FlushWorldRt hard-scissors the final blit at worldTopClipPhys_.
        int top = (worldTopClipLogical_ > 0 && clipY0_ == worldTopClipLogical_) ? 0 : clipY0_;
        RECT r;
        r.left   = std::clamp(clipX0_, 0, worldRtW_);
        r.top    = std::clamp(top, 0, worldRtH_);
        r.right  = std::clamp(std::max(clipX0_, clipX1_), 0, worldRtW_);
        r.bottom = std::clamp(std::max(top, clipY1_), 0, worldRtH_);
        SetCachedScissor(true, &r);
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

    RECT r;
    r.left   = presentX_ + px0;
    r.top    = presentY_ + py0;
    r.right  = presentX_ + std::max(px0, px1);
    r.bottom = presentY_ + std::max(py0, py1);
    SetCachedScissor(true, &r);
}

void D3D9Renderer::SetBasePaletteEntries(int paletteGroup, const W2::ColourPalette* pal) {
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
        uint32_t col = D3DCOLOR_ARGB(0xFF, r, g, b);
        if (basePalette_[idx] != col) {
            basePalette_[idx] = col;
            changed = true;
        }
        if (paletteGroup >= 1 && paletteGroup <= 3) {
            paletteGroup_[idx] = static_cast<uint8_t>(paletteGroup);
        }
    }
    basePalette_[0] = 0x00000000u;

    if (changed && (paletteGroup == 3 || paletteGroup == 0)) {
        for (int i = 1; i < 4; ++i) {
            if (lands_[i].img) lands_[i].dirty.MarkAll();
        }
    }
}

void D3D9Renderer::SetSinglePaletteEntry(int index, uint8_t r, uint8_t g, uint8_t b) {
    if (index <= 0 || index >= 256) return;
    uint32_t col = D3DCOLOR_ARGB(0xFF, r, g, b);
    if (basePalette_[index] == col) return;
    basePalette_[index] = col;
    for (int i = 1; i < 4; ++i) {
        if (lands_[i].img) lands_[i].dirty.MarkAll();
    }
}

void D3D9Renderer::SetFadeState(float fadeBlack, float flashWhite) {
    float nf = std::clamp(fadeBlack, 0.0f, 1.0f);
    float nw = std::clamp(flashWhite, 0.0f, 1.0f);
    if (nf != fadeBlack_ || nw != flashWhite_) {
        FlushQuadBatch();
        fadeBlack_ = nf;
        flashWhite_ = nw;
    }
}

void D3D9Renderer::RegisterTrueColorBitmap(W2::BitmapImage* bmp, TrueColorBitmap&& data) {
    if (!bmp) return;
    trueColorBitmaps_[bmp] = std::move(data);
    if (cachedGradBmp_ == bmp) {
        cachedGradBmp_ = nullptr;
    }
}

void D3D9Renderer::UnregisterTrueColorBitmap(W2::BitmapImage* bmp) {
    if (!bmp) return;
    trueColorBitmaps_.erase(bmp);
    if (cachedGradBmp_ == bmp) {
        cachedGradBmp_ = nullptr;
        gradTopColorIdx_ = -1;
        gradTopTrueColor_ = 0;
    }
}

IDirect3DTexture9* D3D9Renderer::CreateGpuTextureFromPixels(int w, int h, const uint32_t* bgraPixels) {
    if (!device_ || w <= 0 || h <= 0 || !bgraPixels) return nullptr;

    IDirect3DTexture9* sysTex = nullptr;
    if (FAILED(device_->CreateTexture(static_cast<UINT>(w), static_cast<UINT>(h), 1, 0,
                                      D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sysTex, nullptr)) || !sysTex) {
        return nullptr;
    }

    D3DLOCKED_RECT lr = {};
    if (FAILED(sysTex->LockRect(0, &lr, nullptr, 0))) {
        sysTex->Release();
        return nullptr;
    }
    for (int row = 0; row < h; ++row) {
        std::memcpy(static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(row) * static_cast<size_t>(lr.Pitch),
                    bgraPixels + static_cast<size_t>(row) * static_cast<size_t>(w),
                    static_cast<size_t>(w) * 4);
    }
    sysTex->UnlockRect(0);

    IDirect3DTexture9* gpuTex = nullptr;
    if (FAILED(device_->CreateTexture(static_cast<UINT>(w), static_cast<UINT>(h), 1, 0,
                                      D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &gpuTex, nullptr)) || !gpuTex) {
        sysTex->Release();
        return nullptr;
    }

    if (FAILED(device_->UpdateTexture(sysTex, gpuTex))) {
        gpuTex->Release();
        sysTex->Release();
        return nullptr;
    }
    sysTex->Release();
    return gpuTex;
}

bool D3D9Renderer::EnsureSpriteFrameUploaded(TrueColorSprite& spr, int frameIndex) {
    if (frameIndex < 0 || frameIndex >= static_cast<int>(spr.frames.size())) return false;
    SpriteFrame& fr = spr.frames[frameIndex];
    if (fr.uploaded) return fr.d3dTexture != nullptr;
    fr.uploaded = true;

    int texW = 0, texH = 0;
    std::vector<uint32_t> bgra;
    if (!spr.DecodeFramePixels(frameIndex, supportsNPOT_, true, texW, texH, bgra)) {
        return false;
    }

    IDirect3DTexture9* tex = CreateGpuTextureFromPixels(texW, texH, bgra.data());
    fr.d3dTexture = tex;
    return tex != nullptr;
}

void D3D9Renderer::ReleaseSpriteTextures(TrueColorSprite& spr) {
    for (SpriteFrame& fr : spr.frames) {
        if (fr.d3dTexture) {
            static_cast<IDirect3DTexture9*>(fr.d3dTexture)->Release();
            fr.d3dTexture = nullptr;
        }
        fr.uploaded = false;
    }
}

bool D3D9Renderer::LoadSpriteFromStream(int paletteGroup, int bankId, int spriteId, void* w2Stream) {
    if (spriteId < 1 || spriteId >= 1024) return false;
    DestroySprite(spriteId);
    auto spr = std::make_unique<TrueColorSprite>();
    if (!LoadSpriteFromW2Stream(w2Stream, paletteGroup, bankId, *spr)) {
        return false;
    }
    if (spriteId == kDebrisSpriteId) largeDebris_ = IsLargeDebrisSprite(*spr);
    sprites_[spriteId] = std::move(spr);
    return true;
}

bool D3D9Renderer::LoadSpriteFromFile(int paletteGroup, int bankId, int spriteId, const char* filename) {
    if (spriteId < 1 || spriteId >= 1024 || !filename) return false;
    DestroySprite(spriteId);
    auto spr = std::make_unique<TrueColorSprite>();
    if (!LoadSpriteFromDiskFile(filename, paletteGroup, bankId, *spr)) {
        return false;
    }
    if (spriteId == kDebrisSpriteId) largeDebris_ = IsLargeDebrisSprite(*spr);
    sprites_[spriteId] = std::move(spr);
    return true;
}

bool D3D9Renderer::GetSpriteInfo(int spriteId, uint32_t* outSpeed, int* outFlags, int* outFrameCount) const {
    if (spriteId < 1 || spriteId >= 1024 || !sprites_[spriteId]) return false;
    sprites_[spriteId]->GetInfo(outSpeed, outFlags, outFrameCount);
    return true;
}

bool D3D9Renderer::DestroySprite(int spriteId) {
    if (spriteId < 1 || spriteId >= 1024 || !sprites_[spriteId]) return false;
    FlushQuadBatch();
    if (device_ && cachedTex_) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }
    ReleaseSpriteTextures(*sprites_[spriteId]);
    sprites_[spriteId].reset();
    if (spriteId == kDebrisSpriteId) largeDebris_ = false;
    return true;
}

void D3D9Renderer::FlushBank(int bankId) {
    for (int i = 1; i < 1024; ++i) {
        if (sprites_[i] && sprites_[i]->bankId == bankId) {
            DestroySprite(i);
        }
    }
}

bool D3D9Renderer::CreateLandscape(int landId, W2::BitmapImage* fgMask, W2::BitmapImage* landImg) {
    if (landId < 1 || landId >= 4 || !landImg || !landImg->pixels || landImg->bitDepth != 8) return false;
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
            slot.trueColorPixels[i] = RgbaToBgra(tc.paletteRGBA[tc.rawIndices[i]]);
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

    if (initialized_ && device_) {
        device_->CreateTexture(static_cast<UINT>(slot.texWidth), static_cast<UINT>(slot.texHeight), 1, 0,
                               D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &slot.sysTex, nullptr);
        device_->CreateTexture(static_cast<UINT>(slot.texWidth), static_cast<UINT>(slot.texHeight), 1, 0,
                               D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &slot.tex, nullptr);
        if (slot.sysTex) {
            D3DLOCKED_RECT lr = {};
            if (SUCCEEDED(slot.sysTex->LockRect(0, &lr, nullptr, 0))) {
                std::memset(lr.pBits, 0, static_cast<size_t>(slot.texHeight) * static_cast<size_t>(lr.Pitch));
                slot.sysTex->UnlockRect(0);
            }
        }
        RefreshLandscapeIfDirty(landId);
    }
    Log("Created Direct3D 9 landscape #%d (%dx%d, tex=%dx%d, trueColor=%d)",
        landId, slot.width, slot.height, slot.texWidth, slot.texHeight,
        slot.trueColorPixels.empty() ? 0 : 1);
    return true;
}

void D3D9Renderer::UploadLandscapeRect(LandSlot& slot, int x0, int y0, int x1, int y1,
                                       IDirect3DSurface9* srcSurf, IDirect3DSurface9* dstSurf) {
    x0 = std::clamp(x0, 0, slot.width);
    y0 = std::clamp(y0, 0, slot.height);
    x1 = std::clamp(x1, 0, slot.width);
    y1 = std::clamp(y1, 0, slot.height);
    int w = x1 - x0;
    int h = y1 - y0;
    if (w <= 0 || h <= 0) return;

    RECT lockRect = { x0, y0, x1, y1 };
    D3DLOCKED_RECT lr = {};
    if (FAILED(slot.sysTex->LockRect(0, &lr, &lockRect, 0))) return;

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
            uint32_t* dstRow = reinterpret_cast<uint32_t*>(
                static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(row) * static_cast<size_t>(lr.Pitch));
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
            uint32_t* dstRow = reinterpret_cast<uint32_t*>(
                static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(row) * static_cast<size_t>(lr.Pitch));
            for (int col = 0; col < w; ++col) {
                dstRow[col] = basePalette_[srcRow[col]];
            }
        }
    }
    slot.sysTex->UnlockRect(0);

    POINT dstPt = { x0, y0 };
    device_->UpdateSurface(srcSurf, &lockRect, dstSurf, &dstPt);
}

void D3D9Renderer::RefreshLandscapeIfDirty(int landId) {
    if (IsFrameSuspended()) return;
    LandSlot& slot = lands_[landId];
    if (!slot.dirty.IsDirty() || !slot.img || !slot.img->pixels || !device_) return;
    if (!slot.sysTex) {
        device_->CreateTexture(static_cast<UINT>(slot.texWidth), static_cast<UINT>(slot.texHeight), 1, 0,
                               D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &slot.sysTex, nullptr);
    }
    if (!slot.tex) {
        device_->CreateTexture(static_cast<UINT>(slot.texWidth), static_cast<UINT>(slot.texHeight), 1, 0,
                               D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &slot.tex, nullptr);
    }
    if (!slot.sysTex || !slot.tex) return;

    FlushQuadBatch();
    if (cachedTex_ == slot.tex) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }

    IDirect3DSurface9* srcSurf = nullptr;
    IDirect3DSurface9* dstSurf = nullptr;
    if (SUCCEEDED(slot.sysTex->GetSurfaceLevel(0, &srcSurf)) &&
        SUCCEEDED(slot.tex->GetSurfaceLevel(0, &dstSurf))) {
        if (slot.dirty.IsDirtyAll()) {
            UploadLandscapeRect(slot, 0, 0, slot.width, slot.height, srcSurf, dstSurf);
        } else {
            for (const DirtyRect& dr : slot.dirty.Rects()) {
                UploadLandscapeRect(slot, dr.x0, dr.y0, dr.x1, dr.y1, srcSurf, dstSurf);
            }
        }
        slot.dirty.Clear();
    }
    SafeRelease(srcSurf);
    SafeRelease(dstSurf);
}

void D3D9Renderer::UpdateLandscape(int landId, int x0, int y0, int x1, int y1) {
    if (landId < 1 || landId >= 4) return;
    LandSlot& slot = lands_[landId];
    if (!slot.img || !slot.img->pixels) return;
    slot.dirty.Add(x0, y0, x1, y1, slot.width, slot.height);
}

bool D3D9Renderer::DestroyLandscape(int landId) {
    if (landId < 1 || landId >= 4) return false;
    LandSlot& slot = lands_[landId];
    if (!slot.img && !slot.tex && !slot.sysTex) return false;
    FlushQuadBatch();
    if (device_ && cachedTex_ == slot.tex) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }
    SafeRelease(slot.tex);
    SafeRelease(slot.sysTex);
    slot = LandSlot{};
    return true;
}

void D3D9Renderer::FlushQuadBatch() {
    if (!quadBatchOpen_ || quadBatchVerts_.empty() || !device_) {
        quadBatchVerts_.clear();
        quadBatchOpen_ = false;
        return;
    }

    const QuadBatchKey& key = quadBatchKey_;
    D3DVIEWPORT9 vp = {};
    if (worldRtActive_) {
        vp = { 0, 0, static_cast<DWORD>(worldRtW_), static_cast<DWORD>(worldRtH_), 0.0f, 1.0f };
    } else {
        int vpPhysH = key.physicalSpace ? presentH_ : GetWorldPresentHeight();
        vp = {
            static_cast<DWORD>(presentX_), static_cast<DWORD>(presentY_),
            static_cast<DWORD>(presentW_), static_cast<DWORD>(vpPhysH),
            0.0f, 1.0f
        };
    }
    SetCachedViewport(vp);
    if (!key.customScissor) {
        ApplyScissor();
    }

    if (cachedTex_ != key.tex) {
        device_->SetTexture(0, key.tex);
        cachedTex_ = key.tex;
    }
    if (!cachedSamplerInit_ || cachedFilt_ != key.sampFilt) {
        device_->SetSamplerState(0, D3DSAMP_MINFILTER, key.sampFilt);
        device_->SetSamplerState(0, D3DSAMP_MAGFILTER, key.sampFilt);
        cachedFilt_ = key.sampFilt;
    }
    if (!cachedSamplerInit_) {
        device_->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device_->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    if (!cachedSamplerInit_ || cachedAddrU_ != key.addrU) {
        device_->SetSamplerState(0, D3DSAMP_ADDRESSU, key.addrU);
        cachedAddrU_ = key.addrU;
    }
    cachedSamplerInit_ = true;

    if (!cachedBlendValid_ || !cachedBlendEnabled_) {
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        cachedBlendEnabled_ = true;
        cachedBlendValid_ = true;
    }
    if (!cachedDeclSet_) {
        device_->SetVertexDeclaration(vertDecl_);
        cachedDeclSet_ = true;
    }
    if (cachedVS_ != key.vs) {
        device_->SetVertexShader(key.vs);
        cachedVS_ = key.vs;
    }
    if (cachedPS_ != key.ps) {
        device_->SetPixelShader(key.ps);
        cachedPS_ = key.ps;
    }

    const float vsConst[4] = { 2.0f / key.vpW, -2.0f / key.vpH, -1.0f - 1.0f / key.vpW, 1.0f + 1.0f / key.vpH };
    if (!cachedVsConstValid_ || std::memcmp(cachedVsConst_, vsConst, sizeof(vsConst)) != 0) {
        device_->SetVertexShaderConstantF(0, vsConst, 1);
        std::memcpy(cachedVsConst_, vsConst, sizeof(vsConst));
        cachedVsConstValid_ = true;
    }

    const float psParams[4] = { key.alpha, key.fadeBlack, key.flash, key.opaqueNoKey ? 1.0f : 0.0f };
    if (!cachedPsParamsValid_ || std::memcmp(cachedPsParams_, psParams, sizeof(psParams)) != 0) {
        device_->SetPixelShaderConstantF(0, psParams, 1);
        std::memcpy(cachedPsParams_, psParams, sizeof(psParams));
        cachedPsParamsValid_ = true;
    }

    const float psTexSz[4] = {
        key.texW, key.texH,
        (key.texW > 0.0f) ? (1.0f / key.texW) : 0.0f,
        (key.texH > 0.0f) ? (1.0f / key.texH) : 0.0f
    };
    if (!cachedPsTexSzValid_ || std::memcmp(cachedPsTexSz_, psTexSz, sizeof(psTexSz)) != 0) {
        device_->SetPixelShaderConstantF(1, psTexSz, 1);
        std::memcpy(cachedPsTexSz_, psTexSz, sizeof(psTexSz));
        cachedPsTexSzValid_ = true;
    }

    const float psClamp[4] = { key.minU, key.minV, key.maxU, key.maxV };
    if (!cachedPsClampValid_ || std::memcmp(cachedPsClamp_, psClamp, sizeof(psClamp)) != 0) {
        device_->SetPixelShaderConstantF(2, psClamp, 1);
        std::memcpy(cachedPsClamp_, psClamp, sizeof(psClamp));
        cachedPsClampValid_ = true;
    }

    device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST,
                             static_cast<UINT>(quadBatchVerts_.size() / 3),
                             quadBatchVerts_.data(),
                             sizeof(BatchVert));

    quadBatchVerts_.clear();
    quadBatchOpen_ = false;
}

void D3D9Renderer::DrawTexturedQuad(IDirect3DTexture9* tex, float x0, float y0, float x1, float y1,
                                    float u0, float v0, float u1, float v1,
                                    int paletteGroup, float alpha, bool opaqueNoKey,
                                    int filterMode, float texW, float texH,
                                    bool physicalSpace, bool customScissor,
                                    float clampW, float clampH,
                                    bool wrapU, bool forceLinear, bool forcePoint) {
    if (!initialized_ || !tex || presentW_ <= 0 || presentH_ <= 0) return;
    if (!EnsureFrameStarted()) return;

    if (physicalSpace) {
        if (worldRtActive_) FlushWorldRt();
    } else if (!worldRtActive_ && !worldRtFlushed_ && ShouldUseWorldRt()) {
        BeginWorldRt();
    }

    float vpW = physicalSpace ? static_cast<float>(presentW_) : static_cast<float>(renderW_);
    float vpH = physicalSpace ? static_cast<float>(presentH_) : static_cast<float>(renderH_);
    float flash = (paletteGroup == 2) ? flashWhite_ : 0.0f;

    D3DTEXTUREFILTERTYPE sampFilt = forceLinear ? D3DTEXF_LINEAR
                                  : forcePoint  ? D3DTEXF_POINT
                                                : GetTextureFilterD3D();

    if (!hasPS20_) {
        // Fixed-function fallback for pre-SM2.0 Windows XP GPUs
        D3DVIEWPORT9 vp = {};
        if (worldRtActive_) {
            vp = { 0, 0, static_cast<DWORD>(worldRtW_), static_cast<DWORD>(worldRtH_), 0.0f, 1.0f };
        } else {
            int vpPhysH = physicalSpace ? presentH_ : GetWorldPresentHeight();
            vp = {
                static_cast<DWORD>(presentX_), static_cast<DWORD>(presentY_),
                static_cast<DWORD>(presentW_), static_cast<DWORD>(vpPhysH),
                0.0f, 1.0f
            };
        }
        SetCachedViewport(vp);
        if (!customScissor) {
            ApplyScissor();
        }
        device_->SetTexture(0, tex);
        device_->SetSamplerState(0, D3DSAMP_MINFILTER, sampFilt);
        device_->SetSamplerState(0, D3DSAMP_MAGFILTER, sampFilt);
        device_->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device_->SetSamplerState(0, D3DSAMP_ADDRESSU, wrapU ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP);
        device_->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

        float sx = static_cast<float>(vp.Width) / vpW;
        float sy = static_cast<float>(vp.Height) / vpH;
        float px0 = static_cast<float>(vp.X) + x0 * sx - 0.5f;
        float py0 = static_cast<float>(vp.Y) + y0 * sy - 0.5f;
        float px1 = static_cast<float>(vp.X) + x1 * sx - 0.5f;
        float py1 = static_cast<float>(vp.Y) + y1 * sy - 0.5f;

        uint8_t shade = static_cast<uint8_t>(std::clamp(1.0f - fadeBlack_, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8_t aByte = static_cast<uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
        D3DCOLOR col = D3DCOLOR_ARGB(aByte, shade, shade, shade);

        device_->SetVertexShader(nullptr);
        device_->SetPixelShader(nullptr);
        device_->SetFVF(kRhwFvf);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, opaqueNoKey ? D3DTOP_SELECTARG2 : D3DTOP_MODULATE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);

        if (opaqueNoKey) {
            device_->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            device_->SetRenderState(D3DRS_ALPHABLENDENABLE, (alpha < 0.999f) ? TRUE : FALSE);
        } else {
            device_->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
            device_->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
            device_->SetRenderState(D3DRS_ALPHAREF, 2);
            device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        }
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        const RhwVert verts[6] = {
            { px0, py0, 0.0f, 1.0f, col, u0, v0 },
            { px1, py0, 0.0f, 1.0f, col, u1, v0 },
            { px1, py1, 0.0f, 1.0f, col, u1, v1 },
            { px0, py0, 0.0f, 1.0f, col, u0, v0 },
            { px1, py1, 0.0f, 1.0f, col, u1, v1 },
            { px0, py1, 0.0f, 1.0f, col, u0, v1 },
        };
        device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, verts, sizeof(RhwVert));

        if (flash > 0.001f) {
            uint8_t fByte = static_cast<uint8_t>(std::clamp(flash * (1.0f - fadeBlack_), 0.0f, 1.0f) * 255.0f + 0.5f);
            D3DCOLOR fcol = D3DCOLOR_ARGB(fByte, 255, 255, 255);
            const RhwVert fverts[6] = {
                { px0, py0, 0.0f, 1.0f, fcol, u0, v0 },
                { px1, py0, 0.0f, 1.0f, fcol, u1, v0 },
                { px1, py1, 0.0f, 1.0f, fcol, u1, v1 },
                { px0, py0, 0.0f, 1.0f, fcol, u0, v0 },
                { px1, py1, 0.0f, 1.0f, fcol, u1, v1 },
                { px0, py1, 0.0f, 1.0f, fcol, u0, v1 },
            };
            device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
            device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, fverts, sizeof(RhwVert));
            device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        }

        device_->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device_->SetTexture(0, nullptr);
        InvalidateStateCache();
        return;
    }

    int effectiveFilter = (worldRtActive_ && filterMode == 1) ? 2 : filterMode;

    IDirect3DVertexShader9* vs = vsQuad20_;
    IDirect3DPixelShader9* ps = psDirect_;
    if (effectiveFilter == 2) {
        ps = psNearestSnap_;
    } else if (effectiveFilter == 1) {
        if (hasPS30_) {
            vs = vsQuad30_;
            ps = opaqueNoKey ? psBicubicOpaque_ : psBicubicAlpha_;
        } else {
            ps = opaqueNoKey ? psDirect_ : psLinearAlpha_;
        }
    }

    float minU = 0.0f, minV = 0.0f, maxU = wrapU ? 1e6f : 1.0f, maxV = 1.0f;
    if (clampW > 0.0f && texW > 0.0f) {
        minU = 0.5f / texW;
        maxU = (clampW - 0.5f) / texW;
    }
    if (clampH > 0.0f && texH > 0.0f) {
        minV = 0.5f / texH;
        maxV = (clampH - 0.5f) / texH;
    }

    QuadBatchKey key;
    key.tex = tex;
    key.vs = vs;
    key.ps = ps;
    key.sampFilt = sampFilt;
    key.addrU = wrapU ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP;
    key.vpW = vpW;
    key.vpH = vpH;
    key.alpha = alpha;
    key.fadeBlack = fadeBlack_;
    key.flash = flash;
    key.texW = texW;
    key.texH = texH;
    key.minU = minU;
    key.minV = minV;
    key.maxU = maxU;
    key.maxV = maxV;
    key.opaqueNoKey = opaqueNoKey;
    key.physicalSpace = physicalSpace;
    key.customScissor = customScissor;

    constexpr size_t kMaxBatchVerts = 1024 * 6;
    if (quadBatchOpen_ && (!(key == quadBatchKey_) || quadBatchVerts_.size() + 6 > kMaxBatchVerts)) {
        FlushQuadBatch();
    }
    if (!quadBatchOpen_) {
        quadBatchKey_ = key;
        quadBatchOpen_ = true;
    }

    quadBatchVerts_.push_back({ x0, y0, u0, v0 });
    quadBatchVerts_.push_back({ x1, y0, u1, v0 });
    quadBatchVerts_.push_back({ x1, y1, u1, v1 });
    quadBatchVerts_.push_back({ x0, y0, u0, v0 });
    quadBatchVerts_.push_back({ x1, y1, u1, v1 });
    quadBatchVerts_.push_back({ x0, y1, u0, v1 });
}

void D3D9Renderer::DrawSolidTriangles(const float* xyVerts, int vertexCount, int colorIdx,
                                      bool physicalSpace, bool customScissor,
                                      uint32_t overrideColor) {
    if (!initialized_ || vertexCount < 3 || presentW_ <= 0 || presentH_ <= 0) return;
    if (!EnsureFrameStarted()) return;

    FlushQuadBatch();

    if (physicalSpace) {
        if (worldRtActive_) FlushWorldRt();
    } else if (!worldRtActive_ && !worldRtFlushed_ && ShouldUseWorldRt()) {
        BeginWorldRt();
    }

    uint32_t bgra = (overrideColor != 0) ? overrideColor : basePalette_[colorIdx & 0xFF];
    float r = static_cast<float>((bgra >> 16) & 0xFF) / 255.0f;
    float g = static_cast<float>((bgra >> 8) & 0xFF) / 255.0f;
    float b = static_cast<float>(bgra & 0xFF) / 255.0f;
    int group = paletteGroup_[colorIdx & 0xFF];
    float flash = (group == 2) ? flashWhite_ : 0.0f;

    D3DVIEWPORT9 vp = {};
    if (worldRtActive_) {
        vp = { 0, 0, static_cast<DWORD>(worldRtW_), static_cast<DWORD>(worldRtH_), 0.0f, 1.0f };
    } else {
        int vpPhysH = physicalSpace ? presentH_ : GetWorldPresentHeight();
        vp = {
            static_cast<DWORD>(presentX_), static_cast<DWORD>(presentY_),
            static_cast<DWORD>(presentW_), static_cast<DWORD>(vpPhysH),
            0.0f, 1.0f
        };
    }
    SetCachedViewport(vp);
    if (!customScissor) {
        ApplyScissor();
    }

    float vpW = physicalSpace ? static_cast<float>(presentW_) : static_cast<float>(renderW_);
    float vpH = physicalSpace ? static_cast<float>(presentH_) : static_cast<float>(renderH_);

    if (cachedTex_ != nullptr) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }
    if (!cachedBlendValid_ || cachedBlendEnabled_) {
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        cachedBlendEnabled_ = false;
        cachedBlendValid_ = true;
    }

    if (!hasPS20_) {
        if (flash > 0.0f) {
            r += (1.0f - r) * flash;
            g += (1.0f - g) * flash;
            b += (1.0f - b) * flash;
        }
        if (fadeBlack_ > 0.0f) {
            float s = 1.0f - fadeBlack_;
            r *= s; g *= s; b *= s;
        }
        D3DCOLOR col = D3DCOLOR_ARGB(
            255,
            static_cast<uint8_t>(std::clamp(r, 0.0f, 1.0f) * 255.0f + 0.5f),
            static_cast<uint8_t>(std::clamp(g, 0.0f, 1.0f) * 255.0f + 0.5f),
            static_cast<uint8_t>(std::clamp(b, 0.0f, 1.0f) * 255.0f + 0.5f));

        float sx = static_cast<float>(vp.Width) / vpW;
        float sy = static_cast<float>(vp.Height) / vpH;
        std::vector<RhwVert> verts(static_cast<size_t>(vertexCount));
        for (int i = 0; i < vertexCount; ++i) {
            verts[i] = {
                static_cast<float>(vp.X) + xyVerts[2 * i + 0] * sx - 0.5f,
                static_cast<float>(vp.Y) + xyVerts[2 * i + 1] * sy - 0.5f,
                0.0f, 1.0f, col, 0.0f, 0.0f
            };
        }
        device_->SetVertexShader(nullptr);
        device_->SetPixelShader(nullptr);
        device_->SetFVF(kRhwFvf);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
        device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertexCount / 3), verts.data(), sizeof(RhwVert));
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        InvalidateStateCache();
        return;
    }

    const float vsConst[4] = { 2.0f / vpW, -2.0f / vpH, -1.0f - 1.0f / vpW, 1.0f + 1.0f / vpH };
    const float psParams[4] = { 1.0f, fadeBlack_, flash, 1.0f };
    const float psSolid[4] = { r, g, b, 1.0f };

    solidPosUvVerts_.resize(static_cast<size_t>(vertexCount));
    for (int i = 0; i < vertexCount; ++i) {
        solidPosUvVerts_[i] = { xyVerts[2 * i + 0], xyVerts[2 * i + 1], 0.0f, 0.0f };
    }

    if (!cachedDeclSet_) {
        device_->SetVertexDeclaration(vertDecl_);
        cachedDeclSet_ = true;
    }
    if (cachedVS_ != vsQuad20_) {
        device_->SetVertexShader(vsQuad20_);
        cachedVS_ = vsQuad20_;
    }
    if (!cachedVsConstValid_ || std::memcmp(cachedVsConst_, vsConst, sizeof(vsConst)) != 0) {
        device_->SetVertexShaderConstantF(0, vsConst, 1);
        std::memcpy(cachedVsConst_, vsConst, sizeof(vsConst));
        cachedVsConstValid_ = true;
    }
    if (cachedPS_ != psSolid_) {
        device_->SetPixelShader(psSolid_);
        cachedPS_ = psSolid_;
    }
    if (!cachedPsParamsValid_ || std::memcmp(cachedPsParams_, psParams, sizeof(psParams)) != 0) {
        device_->SetPixelShaderConstantF(0, psParams, 1);
        std::memcpy(cachedPsParams_, psParams, sizeof(psParams));
        cachedPsParamsValid_ = true;
    }
    device_->SetPixelShaderConstantF(3, psSolid, 1);
    device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertexCount / 3), solidPosUvVerts_.data(), sizeof(BatchVert));
}

void D3D9Renderer::DrawSprite(int xFp, int yFp, int spriteIdAndFlags, int frameFp) {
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

        if (!EnsureSpriteFrameUploaded(spr, frameIdx)) return;
        const SpriteFrame& fr = spr.frames[frameIdx];
        auto* tex = static_cast<IDirect3DTexture9*>(fr.d3dTexture);
        if (!tex) return;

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
                DrawTexturedQuad(tex, x, qy0, x + qw, qy0 + qh,
                                 u0, 0.0f, u1, vMax,
                                 spr.paletteGroup, 1.0f, false,
                                 filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                                 true, false, cW, cH);
                x += qw;
            }
        } else {
            DrawTexturedQuad(tex, qx0, qy0, qx0 + qw, qy0 + qh,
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

    // Frustum / clip-rect culling (respecting widened chat seam top when offscreen RT is active)
    const float cullTop = static_cast<float>((worldTopClipLogical_ > 0 && clipY0_ == worldTopClipLogical_) ? 0 : clipY0_);
    const float cullBot = static_cast<float>(clipY1_);
    const float cullLeft = static_cast<float>(clipX0_);
    const float cullRight = static_cast<float>(clipX1_);
    if (drawY + fh <= cullTop || drawY >= cullBot) return;
    if (!tileH && (drawX + fw <= cullLeft || drawX >= cullRight)) return;

    if (!EnsureSpriteFrameUploaded(spr, frameIdx)) return;
    const SpriteFrame& fr = spr.frames[frameIdx];
    auto* tex = static_cast<IDirect3DTexture9*>(fr.d3dTexture);
    if (!tex) return;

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
            DrawTexturedQuad(tex,
                             x, drawY, x + fw, drawY + fh,
                             u0, 0.0f, u1, vMax,
                             spr.paletteGroup, spriteAlpha, false,
                             filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                             false, false, cW, cH);
            x += fw;
        }
    } else {
        DrawTexturedQuad(tex,
                         drawX, drawY, drawX + fw, drawY + fh,
                         u0, 0.0f, u1, vMax,
                         spr.paletteGroup, spriteAlpha, false,
                         filterMode, static_cast<float>(fr.texWidth), static_cast<float>(fr.texHeight),
                         false, false, cW, cH);
    }
}

void D3D9Renderer::DrawBitmap(int xFp, int yFp, W2::BitmapImage* img,
                              int sx0, int sy0, int sx1, int sy1, int flags) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !device_ || !img || !img->pixels || img->bitDepth != 8) return;

    int w = sx1 - sx0;
    int h = sy1 - sy0;
    if (w <= 0 || h <= 0) return;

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

    // Flush any queued quads referencing dynBmpTex_ before overwriting its contents.
    FlushQuadBatch();
    if (cachedTex_ == dynBmpTex_) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }

    bool opaque = (flags & 0x400000) != 0;
    bool translucent = (flags & 0x800000) != 0;
    float alpha = translucent ? (5.0f / 6.0f) : 1.0f;

    if (!dynBmpSysTex_ || !dynBmpTex_ || cw > dynBmpTexW_ || ch > dynBmpTexH_) {
        dynBmpTexW_ = AlignTexDim(std::max(dynBmpTexW_, cw));
        dynBmpTexH_ = AlignTexDim(std::max(dynBmpTexH_, ch));
        SafeRelease(dynBmpSysTex_);
        SafeRelease(dynBmpTex_);
        if (FAILED(device_->CreateTexture(static_cast<UINT>(dynBmpTexW_), static_cast<UINT>(dynBmpTexH_), 1, 0,
                                          D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &dynBmpSysTex_, nullptr)) ||
            FAILED(device_->CreateTexture(static_cast<UINT>(dynBmpTexW_), static_cast<UINT>(dynBmpTexH_), 1, 0,
                                          D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &dynBmpTex_, nullptr))) {
            SafeRelease(dynBmpSysTex_);
            SafeRelease(dynBmpTex_);
            return;
        }
    }

    RECT lockRect = { 0, 0, cw, ch };
    D3DLOCKED_RECT lr = {};
    if (FAILED(dynBmpSysTex_->LockRect(0, &lr, &lockRect, 0))) return;

    const int stride = img->strideBytes;
    const uint8_t* src = img->pixels;
    for (int row = 0; row < ch; ++row) {
        const uint8_t* srcRow = src + (cSy0 + row) * stride + cSx0;
        uint32_t* dstRow = reinterpret_cast<uint32_t*>(
            static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(row) * static_cast<size_t>(lr.Pitch));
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
    dynBmpSysTex_->UnlockRect(0);

    IDirect3DSurface9* srcSurf = nullptr;
    IDirect3DSurface9* dstSurf = nullptr;
    if (SUCCEEDED(dynBmpSysTex_->GetSurfaceLevel(0, &srcSurf)) &&
        SUCCEEDED(dynBmpTex_->GetSurfaceLevel(0, &dstSurf))) {
        POINT dstPt = { 0, 0 };
        device_->UpdateSurface(srcSurf, &lockRect, dstSurf, &dstPt);
    }
    SafeRelease(srcSurf);
    SafeRelease(dstSurf);

    float u1 = static_cast<float>(cw) / static_cast<float>(dynBmpTexW_);
    float v1 = static_cast<float>(ch) / static_cast<float>(dynBmpTexH_);
    int filterMode = (GetConfig().textureFilter == TextureFilter::Bicubic) ? 1 : 0;

    if (uiMode_) {
        DrawTexturedQuad(dynBmpTex_, qx0, qy0, qx1, qy1,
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

void D3D9Renderer::DrawChatBitmap(W2::BitmapImage* img, int chatTextWidth, int chatLineHeight, float uiScaleX, float uiScaleY) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !device_ || !img || !img->pixels || img->bitDepth != 8) return;
    if (!EnsureFrameStarted()) return;
    FlushQuadBatch();
    if (worldRtActive_) FlushWorldRt();
    if (cachedTex_ == dynBmpTex_) {
        device_->SetTexture(0, nullptr);
        cachedTex_ = nullptr;
    }

    int bw = img->width;
    int bh = img->height;
    if (bw <= 0 || bh <= 0 || presentW_ <= 0 || presentH_ <= 0 || renderW_ <= 0 || renderH_ <= 0) return;

    if (!dynBmpSysTex_ || !dynBmpTex_ || bw > dynBmpTexW_ || bh > dynBmpTexH_) {
        dynBmpTexW_ = AlignTexDim(std::max(dynBmpTexW_, bw));
        dynBmpTexH_ = AlignTexDim(std::max(dynBmpTexH_, bh));
        SafeRelease(dynBmpSysTex_);
        SafeRelease(dynBmpTex_);
        if (FAILED(device_->CreateTexture(static_cast<UINT>(dynBmpTexW_), static_cast<UINT>(dynBmpTexH_), 1, 0,
                                          D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &dynBmpSysTex_, nullptr)) ||
            FAILED(device_->CreateTexture(static_cast<UINT>(dynBmpTexW_), static_cast<UINT>(dynBmpTexH_), 1, 0,
                                          D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &dynBmpTex_, nullptr))) {
            SafeRelease(dynBmpSysTex_);
            SafeRelease(dynBmpTex_);
            return;
        }
    }

    RECT lockRect = { 0, 0, bw, bh };
    D3DLOCKED_RECT lr = {};
    if (FAILED(dynBmpSysTex_->LockRect(0, &lr, &lockRect, 0))) return;
    for (int row = 0; row < bh; ++row) {
        const uint8_t* srcRow = img->pixels + row * img->strideBytes;
        uint32_t* dstRow = reinterpret_cast<uint32_t*>(
            static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(row) * static_cast<size_t>(lr.Pitch));
        for (int col = 0; col < bw; ++col) {
            uint8_t idx = srcRow[col];
            dstRow[col] = (idx == 0) ? 0xFF000000u : basePalette_[idx];
        }
    }
    dynBmpSysTex_->UnlockRect(0);

    IDirect3DSurface9* srcSurf = nullptr;
    IDirect3DSurface9* dstSurf = nullptr;
    if (SUCCEEDED(dynBmpSysTex_->GetSurfaceLevel(0, &srcSurf)) &&
        SUCCEEDED(dynBmpTex_->GetSurfaceLevel(0, &dstSurf))) {
        POINT dstPt = { 0, 0 };
        device_->UpdateSurface(srcSurf, &lockRect, dstSurf, &dstPt);
    }
    SafeRelease(srcSurf);
    SafeRelease(dstSurf);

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

void D3D9Renderer::DrawLandscape(int xFp, int yFp, int height, int landIdAndFlags) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || height <= 0) return;
    int landId = landIdAndFlags & 0xFFFF;
    if (landId < 1 || landId >= 4) return;
    LandSlot& slot = lands_[landId];
    if (!slot.img) return;

    RefreshLandscapeIfDirty(landId);
    if (!slot.tex) return;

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

void D3D9Renderer::DrawGradient(int y, W2::BitmapImage* gradImg) {
    if (IsFrameSuspended()) return;
    if (!initialized_ || !gradImg || !gradImg->pixels) return;
    int gw = gradImg->width;
    int gh = gradImg->height;
    if (gw <= 0 || gh <= 0) return;

    const bool smooth = GetConfig().smoothSkyGradient;

    if (cachedGradBmp_ != gradImg || !gradTex_) {
        FlushQuadBatch();
        if (cachedTex_ == gradTex_) {
            device_->SetTexture(0, nullptr);
            cachedTex_ = nullptr;
        }
        cachedGradBmp_ = gradImg;
        SafeRelease(gradTex_);
        auto it = trueColorBitmaps_.find(gradImg);
        const bool hasTrue = (it != trueColorBitmaps_.end() &&
                              it->second.width == gw && it->second.height == gh);
        gradTopColorIdx_ = gradImg->pixels[0];
        gradTopTrueColor_ = 0;

        if (smooth) {
            int texH = AlignTexDim(gh);
            std::vector<uint32_t> col1d(static_cast<size_t>(texH), 0xFF000000u);
            for (int row = 0; row < gh; ++row) {
                uint32_t sumR = 0, sumG = 0, sumB = 0;
                for (int col = 0; col < gw; ++col) {
                    if (hasTrue) {
                        uint8_t idx = it->second.rawIndices[static_cast<size_t>(row) * gw + col];
                        uint32_t rgba = it->second.paletteRGBA[idx];
                        sumR += (rgba & 0xFF);
                        sumG += ((rgba >> 8) & 0xFF);
                        sumB += ((rgba >> 16) & 0xFF);
                    } else {
                        uint8_t idx = gradImg->pixels[row * gradImg->strideBytes + col];
                        uint32_t bgra = basePalette_[idx];
                        sumR += ((bgra >> 16) & 0xFF);
                        sumG += ((bgra >> 8) & 0xFF);
                        sumB += (bgra & 0xFF);
                    }
                }
                uint8_t r = static_cast<uint8_t>(sumR / static_cast<uint32_t>(gw));
                uint8_t g = static_cast<uint8_t>(sumG / static_cast<uint32_t>(gw));
                uint8_t b = static_cast<uint8_t>(sumB / static_cast<uint32_t>(gw));
                col1d[row] = D3DCOLOR_ARGB(0xFF, r, g, b);
            }
            for (int row = gh; row < texH; ++row) col1d[row] = col1d[gh - 1];
            if (hasTrue) gradTopTrueColor_ = col1d[0];
            gradTexW_ = 1;
            gradTexH_ = texH;
            gradTex_ = CreateGpuTextureFromPixels(1, texH, col1d.data());
        } else {
            int texW = AlignTexDim(gw);
            int texH = AlignTexDim(gh);
            std::vector<uint32_t> bgraBuf(static_cast<size_t>(texW) * texH, 0xFF000000u);
            for (int row = 0; row < gh; ++row) {
                for (int col = 0; col < gw; ++col) {
                    uint32_t bgra = 0xFF000000u;
                    if (hasTrue) {
                        uint8_t idx = it->second.rawIndices[static_cast<size_t>(row) * gw + col];
                        bgra = RgbaToBgra(it->second.paletteRGBA[idx]) | 0xFF000000u;
                    } else {
                        uint8_t idx = gradImg->pixels[row * gradImg->strideBytes + col];
                        bgra = basePalette_[idx] | 0xFF000000u;
                    }
                    bgraBuf[static_cast<size_t>(row) * texW + col] = bgra;
                }
            }
            if (hasTrue) gradTopTrueColor_ = bgraBuf[0];
            gradTexW_ = texW;
            gradTexH_ = texH;
            gradTex_ = CreateGpuTextureFromPixels(texW, texH, bgraBuf.data());
        }
    }

    if (!gradTex_) return;

    lastGradY0_ = y + focusY_;
    float y0 = static_cast<float>(lastGradY0_);
    float y1 = y0 + static_cast<float>(gh);
    float u1 = smooth ? 1.0f : (static_cast<float>(renderW_) / static_cast<float>(gradTexW_));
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
                     0, static_cast<float>(gradTexW_), static_cast<float>(gradTexH_),
                     false, false, 0.0f, 0.0f,
                     !smooth, smooth, !smooth);

    gradDrawnThisFrame_ = true;
    skyUpperDrawnThisFrame_ = drewUpperSky;
}

void D3D9Renderer::DrawFillRect(int x1, int y1, int x2, int y2, int colorIdx) {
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

void D3D9Renderer::DrawThickLineSegment(float x1, float y1, float x2, float y2, float halfWidth, int colorIdx) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = std::sqrt(dx * dx + dy * dy);
    float nx = 0.0f, ny = 0.0f;
    if (len < 0.001f) {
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

void D3D9Renderer::DrawLineSingle(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int colorIdx) {
    if (IsFrameSuspended()) return;
    if (!initialized_) return;
    float fx1 = static_cast<float>(focusX_) + static_cast<float>(x1Fp) / 65536.0f + 0.5f;
    float fy1 = static_cast<float>(focusY_) + static_cast<float>(y1Fp) / 65536.0f + 0.5f;
    float fx2 = static_cast<float>(focusX_) + static_cast<float>(x2Fp) / 65536.0f + 0.5f;
    float fy2 = static_cast<float>(focusY_) + static_cast<float>(y2Fp) / 65536.0f + 0.5f;
    DrawThickLineSegment(fx1, fy1, fx2, fy2, 0.75f, colorIdx);
}

void D3D9Renderer::DrawLineOutlined(int x1Fp, int y1Fp, int x2Fp, int y2Fp, int innerColorIdx, int outlineColorIdx) {
    if (IsFrameSuspended()) return;
    if (!initialized_) return;
    float fx1 = static_cast<float>(focusX_) + static_cast<float>(x1Fp) / 65536.0f + 0.5f;
    float fy1 = static_cast<float>(focusY_) + static_cast<float>(y1Fp) / 65536.0f + 0.5f;
    float fx2 = static_cast<float>(focusX_) + static_cast<float>(x2Fp) / 65536.0f + 0.5f;
    float fy2 = static_cast<float>(focusY_) + static_cast<float>(y2Fp) / 65536.0f + 0.5f;
    DrawThickLineSegment(fx1, fy1, fx2, fy2, 2.0f, outlineColorIdx);
    DrawThickLineSegment(fx1, fy1, fx2, fy2, 1.0f, innerColorIdx);
}

void D3D9Renderer::DrawPolygon(const int* ptsFp, int count, int colorIdx) {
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

bool D3D9Renderer::Flip() {
    const bool suspended = IsFrameSuspended();
    if (initialized_ && device_ && !suspended) {
        FlushQuadBatch();
        FlushWorldRt();
        EnsureWaterExtensionDrawn();
        FlushQuadBatch();
    } else {
        quadBatchVerts_.clear();
        quadBatchOpen_ = false;
    }

    if (inScene_ && device_) {
        if (cachedTex_) {
            device_->SetTexture(0, nullptr);
            cachedTex_ = nullptr;
        }
        device_->EndScene();
        inScene_ = false;
    }
    InvalidateStateCache();

    // A driver may throttle presentation in the background below the game's
    // simulation rate. Keep pumping the game without waiting for presentation.
    if (initialized_ && device_ && !deviceLost_ && !suspended) {
        HRESULT hr = device_->Present(nullptr, nullptr, nullptr, nullptr);
        if (hr == D3DERR_DEVICELOST) {
            deviceLost_ = true;
        }
    }

    worldRtActive_ = false;
    worldRtFlushed_ = false;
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
