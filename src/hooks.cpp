#include "hooks.h"
#include "config.h"
#include "renderer.h"
#include "motion_interp.h"
#include "w2_abi.h"
#include <windowsx.h>
#include <mmsystem.h>
#include <dsound.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma intrinsic(_ReturnAddress)

namespace W2Render {

namespace {

// =========================================================================
// Zoom Math Helpers
// =========================================================================

inline int ClampInt(int n, int lo, int hi) {
    return n < lo ? lo : (n > hi ? hi : n);
}

inline int RoundInt(double n) {
    return static_cast<int>(std::floor(n + 0.5));
}

inline int LogicalExtent(int worldExtent, double worldScale, double uiScale) {
    if (uiScale <= 0.01) return ClampInt(worldExtent, 1, 32767);
    return ClampInt(RoundInt(worldExtent * worldScale / uiScale), 1, 32767);
}

inline double EaseToward(double value, double target, DWORD elapsedMs) {
    if (value == target || !elapsedMs) return value;
    if (elapsedMs > 100) return value;
    value += (target - value) * (1.0 - std::exp(-static_cast<double>(elapsedMs) / 55.0));
    return std::fabs(target - value) < 0.02 ? target : value;
}

struct MouseRemainder {
    double x = 0.0;
    double y = 0.0;
    void Apply(int& dx, int& dy, double scaleX, double scaleY) {
        if (scaleX <= 0.01) scaleX = 1.0;
        if (scaleY <= 0.01) scaleY = 1.0;
        x += dx / scaleX;
        y += dy / scaleY;
        dx = static_cast<int>(x);
        dy = static_cast<int>(y);
        x -= dx;
        y -= dy;
    }
};

// Dynamic Win32 gesture APIs (Windows 7+ touchscreen pinch)
#ifndef WM_GESTURE
#define WM_GESTURE 0x0119
#define GF_BEGIN   0x00000001
#define GF_END     0x00000004
#define GID_ZOOM   3
#define GC_ZOOM    0x00000001
DECLARE_HANDLE(HGESTUREINFO);
typedef struct tagGESTUREINFO {
    UINT cbSize;
    DWORD dwFlags;
    DWORD dwID;
    HWND hwndTarget;
    POINTS ptsLocation;
    DWORD dwInstanceID;
    DWORD dwSequenceID;
    ULONGLONG ullArguments;
    UINT cbExtraArgs;
} GESTUREINFO, *PGESTUREINFO;
typedef struct tagGESTURECONFIG {
    DWORD dwID;
    DWORD dwWant;
    DWORD dwBlock;
} GESTURECONFIG, *PGESTURECONFIG;
#endif

using GetGestureInfoFn = BOOL (WINAPI*)(HGESTUREINFO, PGESTUREINFO);
using CloseGestureInfoHandleFn = BOOL (WINAPI*)(HGESTUREINFO);
using SetGestureConfigFn = BOOL (WINAPI*)(HWND, DWORD, UINT, PGESTURECONFIG, UINT);

GetGestureInfoFn         g_pGetGestureInfo = nullptr;
CloseGestureInfoHandleFn g_pCloseGestureInfoHandle = nullptr;
SetGestureConfigFn       g_pSetGestureConfig = nullptr;
bool                     g_gestureApiLoaded = false;

void InitTouchGestures(HWND hwnd) {
    if (!g_gestureApiLoaded) {
        g_gestureApiLoaded = true;
        HMODULE u32 = GetModuleHandleA("user32.dll");
        if (u32) {
            g_pGetGestureInfo = reinterpret_cast<GetGestureInfoFn>(GetProcAddress(u32, "GetGestureInfo"));
            g_pCloseGestureInfoHandle = reinterpret_cast<CloseGestureInfoHandleFn>(GetProcAddress(u32, "CloseGestureInfoHandle"));
            g_pSetGestureConfig = reinterpret_cast<SetGestureConfigFn>(GetProcAddress(u32, "SetGestureConfig"));
        }
    }
    if (hwnd && g_pSetGestureConfig) {
        GESTURECONFIG gc = {};
        gc.dwID = GID_ZOOM;
        gc.dwWant = GC_ZOOM;
        gc.dwBlock = 0;
        g_pSetGestureConfig(hwnd, 0, 1, &gc, sizeof(GESTURECONFIG));
    }
}

// =========================================================================
// Resolution, Map Bounds & Zoom State
// =========================================================================

bool g_isCavern = false;
int g_mapWidth = 1920;
int g_mapHeight = 696;
int g_wateredScreenHeight = 2048 + 696 + 158;
int g_requestedWidth = 640;
int g_requestedHeight = 480;
int g_baseWidth = 640;
int g_baseHeight = 480;
int g_targetWidth = 640;
int g_targetHeight = 480;
double g_zoomW = 640.0;
double g_zoomH = 480.0;
double g_zoomAspect = 480.0 / 640.0;
constexpr int kGlobalEatLimit = 480;

// Window / input state
WNDPROC g_origWndProc = nullptr;
bool g_cursorReleased = false;
bool g_windowActive = true;
constexpr UINT_PTR kModalPumpTimerId = 0x57325250; // "W2RP", separate from game timers
HWND g_modalPumpWindow = nullptr;
bool g_modalPumpBusy = false;
float g_mouseAccumX = 0.0f;
float g_mouseAccumY = 0.0f;
int g_uiWheelRemainder = 0;
int g_uiPinchRemainder = 0;
ULONGLONG g_lastPinchDist = 0;
bool g_pinchActive = false;

// Saved DD_Display pointer
void* g_ddDisplay = nullptr;

// =========================================================================
// Split Zoom State
// =========================================================================

bool g_splitZoomInstalled = false;
volatile bool g_frameActive = false;
volatile bool g_renderBusy = false;
volatile unsigned g_directUIDepth = 0;

constexpr int kMinUIStep = 10;      // 1.0x (initial loaded UI size)
constexpr int kMaxUIStep = 30;      // 3.0x
int g_uiStep = kMinUIStep;          // tenths (10..30 => 1.0x..3.0x, 10 = initial size)
double g_uiCurrentStep = static_cast<double>(kMinUIStep);
DWORD g_uiScaleLastTick = 0;
bool g_uiScaleClockStarted = false;

void* g_frameGlobal = nullptr;
void* g_frameDisplay = nullptr;
int g_framePresentH = 0;
double g_worldScaleX = 1.0;
double g_worldScaleY = 1.0;
double g_uiScaleX = 1.0;
double g_uiScaleY = 1.0;

int g_pendingWorldW = 0;
int g_pendingWorldH = 0;
int g_pendingUIStep = 0;

W2::BitmapImage* volatile g_chatBitmap = nullptr;
int g_chatTextWidth = 0;

MouseRemainder g_mouseRemainder;
int g_mouseContext = 0;

void** g_sceneStorage = nullptr;
unsigned g_sceneCapacity = 0;

class UIModeGuard {
    bool prevMode_;
    float prevScaleX_;
    float prevScaleY_;
public:
    UIModeGuard(bool enabled, float scaleX, float scaleY)
        : prevMode_(GetRenderer().IsUIMode()),
          prevScaleX_(GetRenderer().GetUIScaleX()),
          prevScaleY_(GetRenderer().GetUIScaleY()) {
        GetRenderer().SetUIMode(enabled, scaleX, scaleY);
    }
    ~UIModeGuard() {
        GetRenderer().SetUIMode(prevMode_, prevScaleX_, prevScaleY_);
    }
};

// =========================================================================
// File & Resolution Helpers
// =========================================================================

std::string GetGameFilePath(const char* relPath) {
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) dir.resize(pos + 1);
    return dir + relPath;
}

void DetectMapProperties() {
    g_isCavern = false;
    g_mapWidth = 1920;
    g_mapHeight = 696;

    std::string landPath = GetGameFilePath("Data\\land.dat");
    FILE* fLand = fopen(landPath.c_str(), "rb");
    if (fLand) {
        fseek(fLand, 0x08, SEEK_SET);
        uint32_t w = 1920, h = 696;
        if (fread(&w, 4, 1, fLand) == 1 && fread(&h, 4, 1, fLand) == 1) {
            if (w >= 640 && w <= 8192) g_mapWidth = static_cast<int>(w);
            if (h >= 240 && h <= 4096) g_mapHeight = static_cast<int>(h);
        }
        int cavFlag = fgetc(fLand);
        if (cavFlag > 0) {
            g_isCavern = true;
        }
        fclose(fLand);
    }

    if (!g_isCavern) {
        std::string gamePath = GetGameFilePath("Data\\game.dat");
        FILE* fGame = fopen(gamePath.c_str(), "rb");
        if (fGame) {
            fseek(fGame, 0xC4F, SEEK_SET);
            int borderFlag = fgetc(fGame);
            if (borderFlag > 0) {
                g_isCavern = true;
            }
            fclose(fGame);
        }
    }

    g_wateredScreenHeight = g_isCavern ? (g_mapHeight + 158) : (2048 + g_mapHeight + 158);
    Log("Map detected: %dx%d, cavern=%d, initialWateredHeight=%d",
        g_mapWidth, g_mapHeight, g_isCavern ? 1 : 0, g_wateredScreenHeight);
}

int MaxMapWidth() {
    int maxW = g_isCavern ? (g_mapWidth - 4) : (4096 + g_mapWidth - 4);
    return std::max(640, maxW);
}

int MaxWateredHeight() {
    return std::max(480, g_wateredScreenHeight);
}

void ComputeTargetResolution(int reqW, int reqH, int& outW, int& outH) {
    outW = std::clamp(reqW, 640, MaxMapWidth());
    outH = std::clamp(reqH, 480, MaxWateredHeight());
}

void PatchW2Resolution(int targetW, int targetH, bool patchInitSize) {
    targetW = std::clamp(targetW, 240, MaxMapWidth());
    targetH = std::clamp(targetH, 135, MaxWateredHeight());

    g_targetWidth = targetW;
    g_targetHeight = targetH;

    uint32_t w = static_cast<uint32_t>(targetW);
    uint32_t h = static_cast<uint32_t>(targetH);

    // Keep water rising limits strictly at vanilla 480<<16 for 100% online sync compatibility
    W2::PatchDword(W2::VA_PATCH_WATER_CRIT_ZONE, static_cast<uint32_t>(kGlobalEatLimit) << 16);
    W2::PatchDword(W2::VA_PATCH_CAVERN_EAT_LIM,  static_cast<uint32_t>(kGlobalEatLimit) << 16);

    if (patchInitSize) {
        W2::PatchDword(W2::VA_PATCH_INIT_WIDTH,  w);
        W2::PatchDword(W2::VA_PATCH_INIT_HEIGHT, h);
    }

    // Game::render normal branch
    W2::PatchDword(W2::VA_PATCH_RENDER_LEFT, w << 16);
    W2::PatchDword(W2::VA_PATCH_RENDER_TOP,  h << 16);
    W2::PatchDword(W2::VA_PATCH_HSIDES,      w);
    W2::PatchDword(W2::VA_PATCH_VSIDES,      h);
    W2::PatchDword(W2::VA_PATCH_LEFT_OFFSET, (w / 2) << 16);
    W2::PatchDword(W2::VA_PATCH_TOP_OFFSET,  (h / 2) << 16);

    // Game::render chat-open branch
    W2::PatchDword(W2::VA_PATCH_AL_WUNK2,       w << 16);
    W2::PatchDword(W2::VA_PATCH_AL_HSIDES,      w);
    W2::PatchDword(W2::VA_PATCH_AL_RENDER_LEFT, w << 16);
    W2::PatchDword(W2::VA_PATCH_AL_TOPINFIDEL,  h);
    W2::PatchDword(W2::VA_PATCH_AL_RENDER_TOP,  h << 16);
    W2::PatchDword(W2::VA_PATCH_AL_SWUNK1,      (w / 2) << 16);
    W2::PatchDword(W2::VA_PATCH_AL_LEFTOFF,     (w / 2) << 16);

    if (g_ddDisplay) {
        W2::Field<uint32_t>(g_ddDisplay, W2::OFF_DD_WIDTH) = w;
        W2::Field<uint32_t>(g_ddDisplay, W2::OFF_DD_HEIGHT) = h;
    }

    int idealH = (g_zoomAspect > 0.01) ? RoundInt(static_cast<double>(targetW) * g_zoomAspect) : targetH;
    bool waterClamped = (g_wateredScreenHeight < g_baseHeight) && (targetH < idealH);
    GetRenderer().SetWaterClamped(waterClamped);
    GetRenderer().SetLogicalResolution(targetW, targetH);
}

void RequestImmediateRedraw() {
    if (g_renderBusy || g_frameActive) return;
    if (!GetRenderer().IsInitialized()) return;
    if (!*W2::PtrAt<void*>(W2::VA_GLOBAL_GAME_PTR)) return;
    using RenderGameFn = void (__cdecl*)();
    auto renderGame = reinterpret_cast<RenderGameFn>(W2::ResolveVA(W2::VA_RENDER_GAME));
    renderGame();
}

void RequestWorldResize(int newW, int newH) {
    newW = std::clamp(newW, 240, MaxMapWidth());
    newH = std::clamp(newH, 135, MaxWateredHeight());
    if (newW == g_targetWidth && newH == g_targetHeight && g_pendingWorldW == 0) return;

    if (g_splitZoomInstalled && (g_renderBusy || g_frameActive)) {
        g_pendingWorldW = newW;
        g_pendingWorldH = newH;
        return;
    }
    g_pendingWorldW = 0;
    g_pendingWorldH = 0;
    PatchW2Resolution(newW, newH, false);
    RequestImmediateRedraw();
}

void AdjustWorldZoomByDelta(double deltaUnits) {
    if (!GetConfig().enableZoom || deltaUnits == 0.0) return;

    int maxW = std::clamp(g_baseWidth, 640, MaxMapWidth());
    int maxH = std::clamp(g_baseHeight, 480, MaxWateredHeight());
    const double aspect = (g_zoomAspect > 0.01)
                              ? g_zoomAspect
                              : (static_cast<double>(maxH) / static_cast<double>(maxW));

    // Preserve display aspect ratio at zoom limits; allow full map width even when water rises
    const double minW = std::max(240.0, 135.0 / aspect);
    const double maxZoomW = std::max(minW, static_cast<double>(maxW));

    // Positive deltaUnits (scroll up / zoom in / pinch out) shrinks world viewport => zooms IN
    double stepPerNotch = std::max(120.0, static_cast<double>(maxW) * 0.08);
    double pxDelta = -(deltaUnits / 120.0) * stepPerNotch;

    double newW = std::clamp(g_zoomW + pxDelta, minW, maxZoomW);
    double newH = std::min(newW * aspect, static_cast<double>(maxH));

    int iw = RoundInt(newW);
    int ih = RoundInt(newH);
    if (iw == g_targetWidth && ih == g_targetHeight &&
        std::fabs(newW - g_zoomW) < 0.01 && std::fabs(newH - g_zoomH) < 0.01) {
        return;
    }

    g_zoomW = newW;
    g_zoomH = newH;
    Log("WorldZoom -> %dx%d (base=%dx%d)", iw, ih, g_baseWidth, g_baseHeight);
    RequestWorldResize(iw, ih);
}

void ResetWorldZoom() {
    if (!GetConfig().enableZoom) return;
    int targetW = g_baseWidth;
    int targetH = g_baseHeight;
    ComputeTargetResolution(g_requestedWidth, g_requestedHeight, targetW, targetH);
    g_zoomW = static_cast<double>(targetW);
    g_zoomH = static_cast<double>(targetH);
    RequestWorldResize(targetW, targetH);
}

void ChangeUIScale(int direction) {
    if (!g_splitZoomInstalled || !direction) return;
    int current = g_pendingUIStep ? g_pendingUIStep : g_uiStep;
    int next = ClampInt(current + direction, kMinUIStep, kMaxUIStep);
    if (next == current) return;
    if (g_renderBusy || g_frameActive) {
        g_pendingUIStep = next;
        return;
    }
    g_pendingUIStep = 0;
    g_uiStep = next;
    g_mouseRemainder = MouseRemainder{};
    Log("UIZoom -> step=%d (%.1fx)", g_uiStep, g_uiStep / 10.0);
    RequestImmediateRedraw();
}

void ResetUIScale() {
    if (!g_splitZoomInstalled) return;
    if (g_renderBusy || g_frameActive) {
        g_pendingUIStep = kMinUIStep;
        return;
    }
    g_pendingUIStep = 0;
    g_uiStep = kMinUIStep;
    g_mouseRemainder = MouseRemainder{};
    RequestImmediateRedraw();
}

void RecenterCursorInClient(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) return;
    RECT rc = {};
    if (!GetClientRect(hwnd, &rc)) return;
    int cx = (rc.right - rc.left) / 2;
    int cy = (rc.bottom - rc.top) / 2;
    POINT pt = { cx, cy };
    ClientToScreen(hwnd, &pt);
    SetCursorPos(pt.x, pt.y);
    *W2::PtrAt<int32_t>(W2::VA_GLOBAL_CURSOR_X) = cx;
    *W2::PtrAt<int32_t>(W2::VA_GLOBAL_CURSOR_Y) = cy;
}

void SetCursorCaptured(HWND hwnd, bool capture) {
    g_cursorReleased = !capture;
    if (capture) {
        while (ShowCursor(FALSE) >= 0) {}
        RecenterCursorInClient(hwnd);
    } else {
        while (ShowCursor(TRUE) < 0) {}
    }
}

void KeepGameRunning() {
    *W2::PtrAt<int32_t>(W2::VA_GLOBAL_IS_ACTIVE) = 1;
    *W2::PtrAt<int32_t>(W2::VA_GLOBAL_IS_MINIMIZED) = 0;
}

void UpdateWindowActivation(HWND hwnd, bool active) {
    g_windowActive = active;
    KeepGameRunning();
    if (active && !g_cursorReleased) {
        while (ShowCursor(FALSE) >= 0) {}
        RecenterCursorInClient(hwnd);
    } else if (!active) {
        while (ShowCursor(TRUE) < 0) {}
    }
}

void StopModalPump(HWND hwnd) {
    if (hwnd && g_modalPumpWindow == hwnd) {
        KillTimer(hwnd, kModalPumpTimerId);
        g_modalPumpWindow = nullptr;
    }
}

void PumpGameDuringWindowMove(HWND hwnd) {
    // A timer can re-enter through messages dispatched by a game/renderer call.
    if (g_modalPumpWindow != hwnd || g_modalPumpBusy || g_renderBusy || g_frameActive) return;
    if (!*W2::PtrAt<int32_t>(W2::VA_GLOBAL_WND_READY) ||
        *W2::PtrAt<int32_t>(W2::VA_GLOBAL_QUIT_FLAG) ||
        !*W2::PtrAt<void*>(W2::VA_GLOBAL_GAME_PTR)) return;

    g_modalPumpBusy = true;
    using GameTickFn = int (__cdecl*)();
    auto tick = reinterpret_cast<GameTickFn>(W2::ResolveVA(W2::VA_GAME_TICK));
    int state = tick();
    g_modalPumpBusy = false;
    if (state == 5) {
        *W2::PtrAt<int32_t>(W2::VA_GLOBAL_QUIT_FLAG) = 1;
    }
}

// =========================================================================
// Window Subclass Procedure (Mouse, Resize, Alt+Enter, Split Zoom Inputs)
// =========================================================================

LRESULT CALLBACK SubclassedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const Config& cfg = GetConfig();

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_CLOSE:
            // Hide the window immediately so online network drain in Worms 2's
            // shutdown routine (0x00434420) does not leave a frozen window on screen.
            StopModalPump(hWnd);
            SetCursorCaptured(hWnd, false);
            ShowWindow(hWnd, SW_HIDE);
            *W2::PtrAt<int32_t>(W2::VA_GLOBAL_QUIT_FLAG) = 1;
            return 0;

        case WM_SYSCOMMAND:
            // An Alt tap/aborted Alt+Tab must not enter DefWindowProc's modal
            // keyboard menu loop, which blocks the main game/network pump.
            if ((wParam & 0xFFF0) == SC_KEYMENU) return 0;
            break;

        case WM_ENTERSIZEMOVE:
            KeepGameRunning();
            if (!g_modalPumpWindow) {
                if (SetTimer(hWnd, kModalPumpTimerId, 10, nullptr)) {
                    g_modalPumpWindow = hWnd;
                } else {
                    Log("Unable to start window move/resize game timer (err=%lu)", GetLastError());
                }
            }
            return 0;

        case WM_TIMER:
            if (wParam == kModalPumpTimerId) {
                PumpGameDuringWindowMove(hWnd);
                return 0; // Also consume stale timer messages after KillTimer.
            }
            break;

        case WM_EXITSIZEMOVE:
            StopModalPump(hWnd);
            KeepGameRunning();
            return 0;

        case WM_NCDESTROY:
            StopModalPump(hWnd);
            break;

        case WM_MOVE:
            // Hide WM_MOVE from Worms 2's WndProc so minimizing doesn't set
            // VA_GLOBAL_IS_MINIMIZED=1 and stall the game/network loop.
            KeepGameRunning();
            return DefWindowProcA(hWnd, msg, wParam, lParam);

        case WM_SIZE: {
            KeepGameRunning();
            if (wParam != SIZE_MINIMIZED) {
                int cw = LOWORD(lParam);
                int ch = HIWORD(lParam);
                GetRenderer().OnWindowResized(cw, ch);
                if (!g_cursorReleased && g_windowActive) {
                    RecenterCursorInClient(hWnd);
                }
            }
            return 0;
        }

        case WM_ACTIVATE:
            UpdateWindowActivation(hWnd, LOWORD(wParam) != WA_INACTIVE);
            return DefWindowProcA(hWnd, msg, wParam, lParam);

        case WM_NCACTIVATE:
            // Hide activation messages from Worms 2's WndProc to prevent Alt+Tab issues.
            KeepGameRunning();
            return DefWindowProcA(hWnd, msg, wParam, lParam);

        case WM_ACTIVATEAPP: {
            // Always keep Worms 2 believing the app is active & unminimized so it keeps
            // running its render/network loop and doesn't time out in online games on Alt+Tab.
            UpdateWindowActivation(hWnd, wParam != 0);
            return DefWindowProcA(hWnd, msg, wParam, lParam);
        }

        case WM_SETFOCUS:
            UpdateWindowActivation(hWnd, true);
            return DefWindowProcA(hWnd, msg, wParam, lParam);

        case WM_KILLFOCUS:
            UpdateWindowActivation(hWnd, false);
            return DefWindowProcA(hWnd, msg, wParam, lParam);

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && g_windowActive && !g_cursorReleased) {
                SetCursor(nullptr);
                return TRUE;
            }
            return DefWindowProcA(hWnd, msg, wParam, lParam);

        case WM_SYSKEYDOWN:
            if (wParam == VK_RETURN && (lParam & (1 << 29)) && !(lParam & (1 << 30))) {
                if (cfg.altEnterToggle) {
                    GetRenderer().ToggleWindowedBorderless();
                    if (!g_cursorReleased && g_windowActive) {
                        RecenterCursorInClient(hWnd);
                    }
                    return 0;
                }
            }
            break;

        case WM_KEYDOWN:
        case WM_KEYUP: {
            bool isKeyDown = (msg == WM_KEYDOWN);
            bool ctrlHeld = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (isKeyDown && wParam == 'G' && ctrlHeld && !(lParam & (1 << 30))) {
                if (cfg.allowCursorRelease) {
                    SetCursorCaptured(hWnd, g_cursorReleased);
                    return 0;
                }
            }

            if (cfg.enableZoom && cfg.useKeyboardZoom) {
                bool isZoomKey = (wParam == cfg.keyZoomIn || wParam == cfg.keyZoomOut || wParam == cfg.keyZoomReset);
                if (isZoomKey && ctrlHeld && g_splitZoomInstalled) {
                    if (isKeyDown) {
                        if (wParam == cfg.keyZoomReset) {
                            ResetUIScale();
                        } else {
                            ChangeUIScale(wParam == cfg.keyZoomIn ? 1 : -1);
                        }
                    }
                    return 0;
                }

                // Match wkReSolution: only consume the zoom key when it is also the corresponding Numpad +/- key
                bool consumeZoomKey =
                    (wParam == cfg.keyZoomIn && cfg.keyZoomIn == cfg.keyNumpadPlus) ||
                    (wParam == cfg.keyZoomOut && cfg.keyZoomOut == cfg.keyNumpadMinus);

                if (isKeyDown) {
                    if (wParam == cfg.keyZoomReset) {
                        ResetWorldZoom();
                    } else if (wParam == cfg.keyZoomIn) {
                        AdjustWorldZoomByDelta(+120.0);
                    } else if (wParam == cfg.keyZoomOut) {
                        AdjustWorldZoomByDelta(-120.0);
                    }
                }

                if (consumeZoomKey) {
                    return 0;
                }
            }
            break;
        }

        case WM_MOUSEWHEEL: {
            if (!cfg.enableZoom) break;
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta == 0) return 0;

            bool physicalCtrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            bool mkCtrl = (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) != 0;

            // Touchscreens / precision trackpads often synthesize WM_MOUSEWHEEL with MK_CONTROL
            // without the physical Ctrl keyboard key being pressed.
            bool isSyntheticPinch = mkCtrl && !physicalCtrl;

            if (isSyntheticPinch) {
                if (cfg.useTouchscreenZoom) {
                    g_uiWheelRemainder = 0;
                    AdjustWorldZoomByDelta(static_cast<double>(delta));
                    return 0;
                }
                break;
            }

            if (physicalCtrl && g_splitZoomInstalled) {
                if (cfg.useMouseWheel || cfg.useTouchscreenZoom) {
                    g_uiWheelRemainder += delta;
                    int steps = g_uiWheelRemainder / WHEEL_DELTA;
                    if (steps != 0) {
                        g_uiWheelRemainder -= steps * WHEEL_DELTA;
                        ChangeUIScale(steps);
                    }
                    return 0;
                }
                break;
            }

            if (cfg.useMouseWheel) {
                g_uiWheelRemainder = 0;
                AdjustWorldZoomByDelta(static_cast<double>(delta));
                return 0;
            }
            break;
        }

        case WM_GESTURE: {
            if (cfg.enableZoom && cfg.useTouchscreenZoom && g_pGetGestureInfo && g_pCloseGestureInfoHandle) {
                GESTUREINFO gi = {};
                gi.cbSize = sizeof(gi);
                if (g_pGetGestureInfo(reinterpret_cast<HGESTUREINFO>(lParam), &gi)) {
                    if (gi.dwID == GID_ZOOM) {
                        if (gi.dwFlags & GF_BEGIN) {
                            g_lastPinchDist = gi.ullArguments;
                            g_pinchActive = true;
                            g_uiPinchRemainder = 0;
                        } else if (g_pinchActive) {
                            int64_t diff = static_cast<int64_t>(gi.ullArguments) - static_cast<int64_t>(g_lastPinchDist);
                            g_lastPinchDist = gi.ullArguments;
                            if (diff != 0) {
                                bool physicalCtrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                                if (physicalCtrl && g_splitZoomInstalled) {
                                    g_uiPinchRemainder += static_cast<int>(diff);
                                    constexpr int kPinchStepPx = 30;
                                    int steps = g_uiPinchRemainder / kPinchStepPx;
                                    if (steps != 0) {
                                        g_uiPinchRemainder -= steps * kPinchStepPx;
                                        ChangeUIScale(steps);
                                    }
                                } else {
                                    // Convert pinch pixel delta (~30px per wheel notch) into smooth world zoom
                                    AdjustWorldZoomByDelta(static_cast<double>(diff) * 4.0);
                                }
                            }
                        }
                        if (gi.dwFlags & GF_END) {
                            g_pinchActive = false;
                            g_uiPinchRemainder = 0;
                        }
                        g_pCloseGestureInfoHandle(reinterpret_cast<HGESTUREINFO>(lParam));
                        return 0;
                    }
                    g_pCloseGestureInfoHandle(reinterpret_cast<HGESTUREINFO>(lParam));
                }
            }
            break;
        }

        case WM_MBUTTONDOWN: {
            if (cfg.enableZoom && cfg.useMouseWheel) {
                bool ctrlHeld = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                if (ctrlHeld && g_splitZoomInstalled) {
                    ResetUIScale();
                } else {
                    ResetWorldZoom();
                }
                return 0;
            }
            break;
        }

        case WM_LBUTTONDOWN:
            if (g_cursorReleased && g_windowActive) {
                SetCursorCaptured(hWnd, true);
                return 0;
            }
            break;

        case WM_MOUSEMOVE: {
            if (!g_windowActive || g_cursorReleased || IsIconic(hWnd)) {
                return DefWindowProcA(hWnd, msg, wParam, lParam);
            }
            RECT rc = {};
            if (!GetClientRect(hWnd, &rc)) return 0;
            int cx = (rc.right - rc.left) / 2;
            int cy = (rc.bottom - rc.top) / 2;
            int mx = GET_X_LPARAM(lParam);
            int my = GET_Y_LPARAM(lParam);
            if (mx == cx && my == cy) return 0;

            float sens = cfg.mouseSensitivity;
            // Scale delta so 1 physical pixel moves 1 screen pixel in world space
            int pw = 0, ph = 0, px = 0, py = 0;
            GetRenderer().GetPresentRect(px, py, pw, ph);
            int wph = GetRenderer().GetWorldPresentHeight();
            float scaleX = (pw > 0) ? (static_cast<float>(g_targetWidth) / static_cast<float>(pw)) : 1.0f;
            float scaleY = (wph > 0) ? (static_cast<float>(g_targetHeight) / static_cast<float>(wph)) : scaleX;

            g_mouseAccumX += static_cast<float>(mx - cx) * scaleX * sens;
            g_mouseAccumY += static_cast<float>(my - cy) * scaleY * sens;
            int dx = static_cast<int>(g_mouseAccumX);
            int dy = static_cast<int>(g_mouseAccumY);
            g_mouseAccumX -= static_cast<float>(dx);
            g_mouseAccumY -= static_cast<float>(dy);

            *W2::PtrAt<int32_t>(W2::VA_GLOBAL_MOUSE_BTNS) = static_cast<int32_t>(wParam);
            *W2::PtrAt<int32_t>(W2::VA_GLOBAL_MOUSE_DX) += dx;
            *W2::PtrAt<int32_t>(W2::VA_GLOBAL_MOUSE_DY) += dy;

            POINT pt = { cx, cy };
            ClientToScreen(hWnd, &pt);
            SetCursorPos(pt.x, pt.y);
            return 0;
        }

        default:
            break;
    }

    if (g_origWndProc) {
        return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
    }
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

// =========================================================================
// Water-Rise Dynamic Viewport Clamping Hook
// =========================================================================

extern "C" void __stdcall OnW2WaterRise(int newWateredHeight) {
    if (newWateredHeight == g_wateredScreenHeight) return;
    g_wateredScreenHeight = newWateredHeight;
    int maxH = MaxWateredHeight();
    if (g_targetHeight > maxH) {
        int newH = maxH;
        g_zoomH = std::min(g_zoomH, static_cast<double>(newH));
        if (g_splitZoomInstalled && (g_renderBusy || g_frameActive)) {
            g_pendingWorldW = g_targetWidth;
            g_pendingWorldH = newH;
        } else {
            PatchW2Resolution(g_targetWidth, newH, false);
        }
    }
}

__declspec(naked) void Hook_W2WaterRise() {
    __asm {
        push ecx
        push eax
        push edx
        mov edx, [ecx + 27Ch]
        add edx, 0A0h
        shl edx, 10h
        sub edx, [ecx + 9DC8h]
        cmp edx, 1E00000h          // kGlobalEatLimit << 16 (480 << 16)
        jge NotFinalBox
        sub eax, [ecx + 9DC0h]
        jmp NoJitter
    NotFinalBox:
        mov edx, [ecx + 27Ch]
        shl edx, 10h
        cmp edx, [esi + 84h]
        jg NoJitter
        sub eax, 20000h
    NoJitter:
        sar eax, 10h
        push eax
        call OnW2WaterRise
        pop edx
        pop eax
        pop ecx
        // Execute original overwritten 9 bytes at 0x4285FE:
        mov eax, [esi + 74h]
        mov ecx, [eax + 9DCCh]
        ret
    }
}

// =========================================================================
// Split Zoom Hooks (OpenGL-native independent World / UI zoom)
// =========================================================================

using NativeVoidMethod   = int (__thiscall*)(void*);
using NativeSceneMethod  = void (__thiscall*)(void*, void*, void*);
using NativeSizeMethod   = int* (__thiscall*)(void*, int*, int*);
using NativeMouseMethod  = int (__thiscall*)(void*, int*, int*, int*);
using NativeDrawCompare  = int (__cdecl*)(const void*, const void*);

int UILogicalHeight(int savedH) {
    if (g_framePresentH > 0 && g_uiScaleY > 0.01) {
        double chatRows = static_cast<double>(std::max(0, g_targetHeight - savedH));
        double availPhysH = static_cast<double>(g_framePresentH) - chatRows * g_worldScaleY;
        return std::max(1, RoundInt(availPhysH / g_uiScaleY));
    }
    return LogicalExtent(savedH, g_worldScaleY, g_uiScaleY);
}

class LayoutScope {
    void* global_ = nullptr;
    int savedW_ = 0;
    int savedH_ = 0;
public:
    explicit LayoutScope(void* g) {
        if (!g_frameActive || !g || g != g_frameGlobal) return;
        global_ = g;
        savedW_ = W2::Field<int32_t>(global_, 0x3114);
        savedH_ = W2::Field<int32_t>(global_, 0x3118);
        W2::Field<int32_t>(global_, 0x3114) = LogicalExtent(savedW_, g_worldScaleX, g_uiScaleX);
        W2::Field<int32_t>(global_, 0x3118) = UILogicalHeight(savedH_);
        _ReadWriteBarrier();
    }
    ~LayoutScope() {
        if (!global_) return;
        _ReadWriteBarrier();
        W2::Field<int32_t>(global_, 0x3114) = savedW_;
        W2::Field<int32_t>(global_, 0x3118) = savedH_;
        _ReadWriteBarrier();
    }
};

template <uintptr_t TargetRva, size_t GlobalOffset>
int __fastcall SplitZoom_LayoutHook(void* self, void*) {
    LayoutScope scope(W2::Field<void*>(self, GlobalOffset));
    const bool direct = g_frameActive && (GlobalOffset == 0x5C9C);
    if (direct) ++g_directUIDepth;
    auto fn = reinterpret_cast<NativeVoidMethod>(W2::ExeBase() + TargetRva);
    int result = fn(self);
    if (direct) --g_directUIDepth;
    return result;
}

// =========================================================================
// Chat Font & Layout Helpers
// =========================================================================

bool g_chatFontHooksInstalled = false;

int GetChatLineHeight() {
    switch (GetConfig().chatFont) {
        case ChatFont::Medium:
            return 16;
        case ChatFont::Large:
            return 24;
        case ChatFont::Small:
        case ChatFont::Default:
        default:
            return 12;
    }
}

int GetActiveChatLineHeight() {
    return g_chatFontHooksInstalled ? GetChatLineHeight() : 12;
}

int GetChatInputFontId() {
    switch (GetConfig().chatFont) {
        case ChatFont::Small:   return 7;  // smlwht1.fnt (12px)
        case ChatFont::Medium:  return 15; // stdwht1.fnt (16px)
        case ChatFont::Large:   return 23; // medwht1.fnt (24px)
        case ChatFont::Default:
        default:                return 8;  // smlwht2.fnt (12px)
    }
}

int MapChatFontId(int origFontId) {
    const ChatFont cf = GetConfig().chatFont;
    if (cf == ChatFont::Default) {
        return origFontId;
    }
    if (origFontId == 7 || origFontId == 8) {
        return GetChatInputFontId();
    }
    // Scale colored chat fonts (1=red, 2=blue, 3=green, 4=yellow, 5=purple, 6=cyan)
    // to match the selected font family height.
    if (origFontId >= 1 && origFontId <= 6) {
        switch (cf) {
            case ChatFont::Medium: return origFontId + 8;  // 9..14 (std*1)
            case ChatFont::Large:  return origFontId + 16; // 17..22 (med*1)
            case ChatFont::Small:
            default:               return origFontId;      // 1..6 (sml*1)
        }
    }
    return origFontId;
}

void EnsureChatPlayerColumns(void* game) {
    if (!game) return;
    int lineH = GetChatLineHeight();
    if (lineH <= 12) return;
    auto* chatBmp = W2::Field<W2::BitmapImage*>(game, 0x10);
    if (!chatBmp || chatBmp->width <= 0) return;
    int numCols = W2::Field<int32_t>(game, 0x170);
    if (numCols <= 0) return;

    int desiredColW = (lineH >= 24) ? 224 : 168;
    int maxColW = std::max(120, (chatBmp->width / 2) / numCols);
    int targetColW = std::min(desiredColW, maxColW);
    if (W2::Field<int32_t>(game, 0x16C) != targetColW) {
        W2::Field<int32_t>(game, 0x16C) = targetColW;
        W2::Field<int32_t>(game, 0x168) = std::max(64, chatBmp->width - numCols * targetColW);
    }
}

using BmpSetClipFn   = void (__thiscall*)(W2::BitmapImage*, int, int, int, int);
using BmpDrawHLineFn = int  (__thiscall*)(W2::BitmapImage*, int, int, int, int);
using BmpDrawVLineFn = int  (__thiscall*)(W2::BitmapImage*, int, int, int, int);
using BmpFillRectFn  = int  (__thiscall*)(W2::BitmapImage*, int, int, int, int, int);
using BmpBlitFn      = int  (__thiscall*)(W2::BitmapImage*, int, int, int, int, W2::BitmapImage*, int, int, int);
using DisplayFontFn  = int  (__thiscall*)(void*, int, W2::BitmapImage*, int, int, const char*, int*, int*);
using DisplayBmpFn   = int  (__thiscall*)(void*, int, int, W2::BitmapImage*, int, int, int, int, int);

inline void BmpSetClip(W2::BitmapImage* bmp, int x0, int y0, int x1, int y1) {
    auto** vt = reinterpret_cast<void**>(bmp->vtable);
    reinterpret_cast<BmpSetClipFn>(vt[0x08 / 4])(bmp, x0, y0, x1, y1);
}

inline void BmpDrawHLine(W2::BitmapImage* bmp, int x0, int x1, int y, int color) {
    auto** vt = reinterpret_cast<void**>(bmp->vtable);
    reinterpret_cast<BmpDrawHLineFn>(vt[0x24 / 4])(bmp, x0, x1, y, color);
}

inline void BmpDrawVLine(W2::BitmapImage* bmp, int x, int y0, int y1, int color) {
    auto** vt = reinterpret_cast<void**>(bmp->vtable);
    reinterpret_cast<BmpDrawVLineFn>(vt[0x28 / 4])(bmp, x, y0, y1, color);
}

inline void BmpFillRect(W2::BitmapImage* bmp, int x0, int y0, int x1, int y1, int color) {
    auto** vt = reinterpret_cast<void**>(bmp->vtable);
    reinterpret_cast<BmpFillRectFn>(vt[0x2C / 4])(bmp, x0, y0, x1, y1, color);
}

inline void BmpBlit(W2::BitmapImage* dst, int dstX, int dstY, int w, int h,
                    W2::BitmapImage* src, int srcX, int srcY, int flags) {
    auto** vt = reinterpret_cast<void**>(dst->vtable);
    reinterpret_cast<BmpBlitFn>(vt[0x3C / 4])(dst, dstX, dstY, w, h, src, srcX, srcY, flags);
}

inline void DisplayRenderFont(void* display, int fontId, W2::BitmapImage* dst,
                              int x, int y, const char* text, int* outW, int* outH) {
    auto** vt = *reinterpret_cast<void***>(display);
    reinterpret_cast<DisplayFontFn>(vt[0x38 / 4])(display, fontId, dst, x, y, text, outW, outH);
}

inline void DisplayDrawBitmap(void* display, int xFp, int yFp, W2::BitmapImage* bmp,
                              int sx0, int sy0, int sx1, int sy1, int flags) {
    auto** vt = *reinterpret_cast<void***>(display);
    reinterpret_cast<DisplayBmpFn>(vt[0x6C / 4])(display, xFp, yFp, bmp, sx0, sy0, sx1, sy1, flags);
}

void* __fastcall Hook_ChatBitmapCtor(void* bmp, void*, int width, int height, int bitDepth) {
    using BmpCtorFn = void* (__thiscall*)(void*, int, int, int);
    auto orig = reinterpret_cast<BmpCtorFn>(W2::ResolveVA(W2::VA_BITMAP_CTOR));
    int numLines = (height > 16) ? ((height - 16) / 12) : 5;
    int newHeight = (numLines + 1) * GetChatLineHeight() + 4;
    return orig(bmp, width, newHeight, bitDepth);
}

void* __fastcall Hook_ChatEditBoxCtor(void* editBox, void*, void* display, int fontId,
                                      int width, int height, int maxChars, int cursorColor) {
    using EditBoxCtorFn = void* (__thiscall*)(void*, void*, int, int, int, int, int);
    auto orig = reinterpret_cast<EditBoxCtorFn>(W2::ResolveVA(W2::VA_EDITBOX_CTOR));
    (void)fontId;
    (void)height;
    return orig(editBox, display, GetChatInputFontId(), width, GetChatLineHeight(), maxChars, cursorColor);
}

void __fastcall Hook_GameAddChatLine(void* game, void*, int fontId, const char* text, int noLog) {
    if (!game) return;
    char* chatBuf = W2::PtrAt<char>(W2::VA_CHAT_LINE_BUF);
    if (text) {
        std::strncpy(chatBuf, text, 2047);
        chatBuf[2047] = '\0';
    } else {
        chatBuf[0] = '\0';
    }

    void* global = W2::Field<void*>(game, 0x5C9C);
    if (!noLog && global && W2::Field<uint8_t>(global, 0x9DBA) != 0) {
        using ChatLogWriteFn = void (__thiscall*)(void*, const char*);
        auto logFn = reinterpret_cast<ChatLogWriteFn>(W2::ResolveVA(W2::VA_CHAT_LOG_WRITE));
        logFn(static_cast<uint8_t*>(game) + 0x5C94, chatBuf);
    }

    auto* chatBmp = W2::Field<W2::BitmapImage*>(game, 0x10);
    if (!chatBmp || !global) return;
    void* display = W2::Field<void*>(global, 0x04);
    if (!display) return;

    EnsureChatPlayerColumns(game);

    int numLines = std::max(1, W2::Field<int32_t>(game, 0x12C));
    int chatTextW = W2::Field<int32_t>(game, 0x168);
    if (chatTextW <= 0 || chatTextW > chatBmp->width) {
        chatTextW = chatBmp->width;
    }

    int lineH = GetChatLineHeight();
    int histH = numLines * lineH;
    int lastRowY = 1 + (numLines - 1) * lineH;
    int scrollH = (numLines > 1) ? ((numLines - 1) * lineH) : 0;

    if (scrollH > 0 && chatTextW > 2) {
        BmpBlit(chatBmp, 1, 1, chatTextW - 2, scrollH, chatBmp, 1, 1 + lineH, 0);
    }
    if (chatTextW > 2) {
        BmpFillRect(chatBmp, 1, lastRowY, chatTextW - 1, histH + 1, 0);
    }
    BmpSetClip(chatBmp, 2, lastRowY, chatTextW, lastRowY + lineH);

    int outW = 0, outH = 0;
    DisplayRenderFont(display, MapChatFontId(fontId), chatBmp, 2, lastRowY, chatBuf, &outW, &outH);

    BmpSetClip(chatBmp, 0, 0, chatBmp->width, chatBmp->height);
}

void __fastcall Hook_GameDrawPlayerList(void* game, void*) {
    if (!game) return;
    void* global = W2::Field<void*>(game, 0x5C9C);
    auto* chatBmp = W2::Field<W2::BitmapImage*>(game, 0x10);
    if (!global || !chatBmp) return;
    void* net = W2::Field<void*>(global, 0x18);
    void* display = W2::Field<void*>(global, 0x04);
    if (!net || !display) return;

    EnsureChatPlayerColumns(game);

    auto** netVt = *reinterpret_cast<void***>(net);
    using NetCountFn   = int (__thiscall*)(void*);
    using NetFlagFn    = int (__thiscall*)(void*, int);
    using NetNameFn    = const char* (__thiscall*)(void*, int);
    auto netGetCount   = reinterpret_cast<NetCountFn>(netVt[0x08 / 4]);
    auto netIsSpecial  = reinterpret_cast<NetFlagFn>(netVt[0x0C / 4]);
    auto netIsConn     = reinterpret_cast<NetFlagFn>(netVt[0x10 / 4]);
    auto netGetName    = reinterpret_cast<NetNameFn>(netVt[0x38 / 4]);

    int numPlayers = netGetCount(net);
    int numLines   = std::max(1, W2::Field<int32_t>(game, 0x12C));
    int lineH      = GetChatLineHeight();
    int chatTextW  = W2::Field<int32_t>(game, 0x168);
    int colW       = W2::Field<int32_t>(game, 0x16C);
    int numCols    = W2::Field<int32_t>(game, 0x170);
    int borderCol  = W2::Field<int32_t>(global, 0x310C);
    int bw         = chatBmp->width;
    int bh         = chatBmp->height;

    int clearBottom = std::min(bh - 1, (numLines + 1) * lineH + 2);
    if (chatTextW + 1 < bw - 1) {
        BmpFillRect(chatBmp, chatTextW + 1, 1, bw - 1, clearBottom, 0);
    }

    int selfId = static_cast<int>(W2::Field<int8_t>(global, 0x9D44));
    int baseNameOffset = (lineH >= 24) ? 52 : ((lineH >= 16) ? 36 : 24);
    int displayIdx = 0;

    for (int i = 0; i < numPlayers; ++i) {
        if (i == selfId) continue;

        int rowsPerCol = numLines + 1;
        int col = displayIdx / rowsPerCol;
        int row = displayIdx % rowsPerCol;
        ++displayIdx;

        int cellX = chatTextW + col * colW;
        int cellY = row * lineH + 1;
        BmpSetClip(chatBmp, cellX, cellY, cellX + colW, cellY + lineH);

        int origFont = 8;
        if (netIsSpecial(net, i) != 0) {
            origFont = 2;
        } else if (netIsConn(net, i) != 0) {
            uint16_t timeoutSec = W2::Field<uint16_t>(global, 0x9B88);
            int threshold = (static_cast<int>(timeoutSec) * 5 - 50) * 10;
            int lag = W2::Field<int32_t>(game, 0xF8 + static_cast<size_t>(i) * 4);
            origFont = (threshold >= lag) ? 1 : 7;
        }

        const bool connected = (netIsConn(net, i) != 0);
        int fkeyW = 0, fkeyH = 0;
        if (connected) {
            char fkeyBuf[16] = {};
            std::snprintf(fkeyBuf, sizeof(fkeyBuf), "F%d:", displayIdx);
            int chatEnabled = W2::Field<int32_t>(game, 0x134 + static_cast<size_t>(i) * 4);
            int fkeyOrigFont = (chatEnabled >= 1) ? 7 : 8;
            DisplayRenderFont(display, MapChatFontId(fkeyOrigFont), chatBmp,
                              cellX + 2, cellY, fkeyBuf, &fkeyW, &fkeyH);
        }

        const char* playerName = netGetName(net, i);
        if (!playerName) playerName = "";
        int nameX = cellX + std::max(baseNameOffset, (fkeyW > 0) ? (2 + fkeyW + 2) : baseNameOffset);
        int nameW = 0, nameH = 0;
        DisplayRenderFont(display, MapChatFontId(origFont), chatBmp,
                          nameX, cellY, playerName, &nameW, &nameH);

        if (connected) {
            uint8_t numTeams = W2::Field<uint8_t>(global, 0x954F);
            int teamCount = 0;
            for (int t = 0; t < static_cast<int>(numTeams); ++t) {
                int owner = static_cast<int>(W2::Field<int8_t>(global, 0x9550 + static_cast<size_t>(t) * 0x108));
                if (owner == i) ++teamCount;
            }
            if (teamCount > 0) {
                int barRight = cellX + colW;
                int barX = barRight - teamCount * 4;
                BmpFillRect(chatBmp, barX - 1, cellY, barRight, cellY + lineH, 0);
                for (int t = 0; t < static_cast<int>(numTeams); ++t) {
                    int owner = static_cast<int>(W2::Field<int8_t>(global, 0x9550 + static_cast<size_t>(t) * 0x108));
                    if (owner == i) {
                        int teamColor = W2::Field<int32_t>(global, 0x30EC + static_cast<size_t>(t) * 4);
                        BmpFillRect(chatBmp, barX, cellY + 1, barX + 3, cellY + lineH - 1, teamColor);
                        barX += 4;
                    }
                }
            }
        }
    }

    BmpSetClip(chatBmp, 0, 0, bw, bh);

    int divBottom = std::min(bh, (numLines + 1) * lineH + 3);
    for (int c = 0; c < numCols; ++c) {
        BmpDrawVLine(chatBmp, chatTextW + c * colW, 0, divBottom, borderCol);
    }
}

int __fastcall Hook_GameRenderChat(void* game, void*) {
    if (!game) return 0;
    void* global = W2::Field<void*>(game, 0x5C9C);
    auto* chatBmp = W2::Field<W2::BitmapImage*>(game, 0x10);
    void* editBox = W2::Field<void*>(game, 0x14);
    if (!global || !chatBmp || !editBox) return 0;
    void* display = W2::Field<void*>(global, 0x04);
    if (!display) return 0;

    EnsureChatPlayerColumns(game);

    using EditIsDirtyFn = int (__thiscall*)(void*);
    using EditRenderFn  = W2::BitmapImage* (__thiscall*)(void*, int, int*, int*);
    auto editIsDirty = reinterpret_cast<EditIsDirtyFn>(W2::ResolveVA(W2::VA_EDITBOX_IS_DIRTY));
    auto editRender  = reinterpret_cast<EditRenderFn>(W2::ResolveVA(W2::VA_EDITBOX_RENDER));

    int numLines = std::max(1, W2::Field<int32_t>(game, 0x12C));
    int lineH = GetChatLineHeight();

    if (editIsDirty(editBox) != 0) {
        W2::Field<int32_t>(game, 0x244) = 0x19;
    }

    int drawCursor = 0;
    if (W2::Field<int32_t>(game, 0x204) != 0) {
        int tick = W2::Field<int32_t>(global, 0x9DD8);
        if (((tick / 16) & 1) != 0 || W2::Field<int32_t>(game, 0x244) != 0) {
            drawCursor = 1;
        }
    }

    int editW = 0, editH = 0;
    W2::BitmapImage* editBmp = editRender(editBox, drawCursor, &editW, &editH);

    int chatTextW = W2::Field<int32_t>(game, 0x168);
    if (chatTextW <= 0 || chatTextW > chatBmp->width) {
        chatTextW = chatBmp->width;
    }

    int histH = numLines * lineH;
    int inputY = histH + 2;
    int blitW = std::max(0, chatTextW - 4);
    if (editBmp && blitW > 0 && editH > 0) {
        BmpBlit(chatBmp, 2, inputY, blitW, editH, editBmp, 0, 0, 0);
    }

    int borderCol = W2::Field<int32_t>(global, 0x310C);
    int bw = chatBmp->width;
    int bh = chatBmp->height;
    int borderBottom = std::min(bh, (numLines + 1) * lineH + 3);
    int divY = histH + 1;

    BmpDrawHLine(chatBmp, 0, bw, 0, borderCol);
    BmpDrawHLine(chatBmp, 0, bw, borderBottom - 1, borderCol);
    BmpDrawHLine(chatBmp, 0, chatTextW, divY, borderCol);
    BmpDrawVLine(chatBmp, bw - 1, 0, borderBottom, borderCol);
    BmpDrawVLine(chatBmp, 0, 0, borderBottom, borderCol);

    DisplayDrawBitmap(display, 0, 0, chatBmp, 0, 0, bw, bh, 0x400000);
    return 1;
}

bool InstallChatFontHooks() {
    if (GetConfig().chatFont == ChatFont::Default) {
        return true; // Native Worms 2 default — no changes made
    }

    struct ChatSiteCheck {
        uintptr_t va;
        uint8_t expected[6];
        size_t len;
    };
    static const ChatSiteCheck kChecks[] = {
        { W2::VA_GAME_CHAT_BMP_CALL,  { 0xE8, 0x74, 0xD3, 0xFF, 0xFF, 0x00 }, 5 },
        { W2::VA_GAME_CHAT_EDIT_CALL, { 0xE8, 0x08, 0xC3, 0x01, 0x00, 0x00 }, 5 },
        { W2::VA_GAME_ADD_CHAT_LINE,  { 0x83, 0xEC, 0x08, 0x53, 0x56, 0x00 }, 5 },
        { W2::VA_GAME_DRAW_PLAYERS,   { 0x81, 0xEC, 0x24, 0x01, 0x00, 0x00 }, 6 },
        { W2::VA_GAME_RENDER_CHAT,    { 0x83, 0xEC, 0x10, 0x53, 0x56, 0x00 }, 5 },
    };

    for (const ChatSiteCheck& c : kChecks) {
        if (std::memcmp(reinterpret_cast<const void*>(W2::ResolveVA(c.va)), c.expected, c.len) != 0) {
            Log("ChatFont: byte verification failed at VA 0x%08X; keeping native chat font.",
                static_cast<unsigned>(c.va));
            return false;
        }
    }

    bool ok = true;
    ok &= W2::WriteJump(W2::VA_GAME_CHAT_BMP_CALL,  reinterpret_cast<const void*>(Hook_ChatBitmapCtor),     5, true);
    ok &= W2::WriteJump(W2::VA_GAME_CHAT_EDIT_CALL, reinterpret_cast<const void*>(Hook_ChatEditBoxCtor),    5, true);
    ok &= W2::WriteJump(W2::VA_GAME_ADD_CHAT_LINE,  reinterpret_cast<const void*>(Hook_GameAddChatLine),    5, false);
    ok &= W2::WriteJump(W2::VA_GAME_DRAW_PLAYERS,   reinterpret_cast<const void*>(Hook_GameDrawPlayerList), 6, false);
    ok &= W2::WriteJump(W2::VA_GAME_RENDER_CHAT,    reinterpret_cast<const void*>(Hook_GameRenderChat),     5, false);
    g_chatFontHooksInstalled = ok;
    Log("ChatFont hooks installed (ok=%d, fontId=%d, lineH=%d)",
        ok ? 1 : 0, GetChatInputFontId(), GetChatLineHeight());
    return ok;
}

int __fastcall SplitZoom_ChatHook(void* game, void*) {
    auto fn = reinterpret_cast<NativeVoidMethod>(W2::ExeBase() + 0x46360);
    if (!g_frameActive || W2::Field<void*>(game, 0x5C9C) != g_frameGlobal) {
        return fn(game);
    }
    auto* bitmap = W2::Field<W2::BitmapImage*>(game, 0x10);
    if (!bitmap || bitmap->bitDepth != 8) {
        return fn(game);
    }
    EnsureChatPlayerColumns(game);
    int savedW = W2::Field<int32_t>(g_frameGlobal, 0x3114);
    W2::Field<int32_t>(g_frameGlobal, 0x3114) = bitmap->width;
    g_chatTextWidth = W2::Field<int32_t>(game, 0x168);
    g_chatBitmap = bitmap;
    _ReadWriteBarrier();
    int result = fn(game);
    _ReadWriteBarrier();
    g_chatBitmap = nullptr;
    W2::Field<int32_t>(g_frameGlobal, 0x3114) = savedW;
    return result;
}

int* __fastcall SplitZoom_SizeHook(void* bitmap, void*, int* w, int* h) {
    uintptr_t callerRva = reinterpret_cast<uintptr_t>(_ReturnAddress()) - W2::ExeBase();
    auto fn = reinterpret_cast<NativeSizeMethod>(W2::ResolveVA(W2::VA_BITMAP_SIZE));
    int* result = fn(bitmap, w, h);
    if (g_frameActive && callerRva == 0x46661 && h && g_worldScaleY > 0.01) {
        *h = ClampInt(RoundInt(*h * g_uiScaleY / g_worldScaleY), 1, std::max(1, g_targetHeight - 1));
    }
    return result;
}

int __fastcall SplitZoom_MouseHook(void* mouse, void*, int* dx, int* dy, int* buttons) {
    uintptr_t callerRva = reinterpret_cast<uintptr_t>(_ReturnAddress()) - W2::ExeBase();
    auto fn = reinterpret_cast<NativeMouseMethod>(W2::ResolveVA(W2::VA_DD_MOUSE_READ));
    int result = fn(mouse, dx, dy, buttons);
    int context = (callerRva >= 0x124B0 && callerRva < 0x12740) ? 1 :
                  (callerRva >= 0x47A40 && callerRva < 0x47BD0) ? 2 :
                  (callerRva >= 0x47DD0 && callerRva < 0x48080) ? 3 : 0;
    if (context != g_mouseContext) {
        g_mouseRemainder = MouseRemainder{};
        g_mouseContext = context;
    }
    if (context && dx && dy) {
        // WM_MOUSEMOVE scales raw client pixels by (1 / worldScale) so world aiming is 1:1.
        // Convert to UI coordinates where 1 screen pixel = (1 / uiScale) logical UI pixels.
        double ratioX = (g_worldScaleX > 0.01) ? (g_uiScaleX / g_worldScaleX) : g_uiScaleX;
        double ratioY = (g_worldScaleY > 0.01) ? (g_uiScaleY / g_worldScaleY) : g_uiScaleY;
        g_mouseRemainder.Apply(*dx, *dy, ratioX, ratioY);
    }
    return result;
}

bool ReadSceneQueueLayout(DWORD& countOffset, DWORD& callsOffset) {
    const uint8_t* code = reinterpret_cast<const uint8_t*>(W2::ResolveVA(W2::VA_GAMESCENE_RENDER));
    if (std::memcmp(code + 0x05, "\x8B\x81", 2) != 0 ||
        std::memcmp(code + 0x17, "\x8D\x8E", 2) != 0 ||
        std::memcmp(code + 0x26, "\x8B\x86", 2) != 0 ||
        std::memcmp(code + 0x37, "\x8D\x8C\x86", 3) != 0) {
        return false;
    }
    DWORD loopCountOffset = 0, loopCallsOffset = 0;
    std::memcpy(&countOffset, code + 0x07, 4);
    std::memcpy(&callsOffset, code + 0x19, 4);
    std::memcpy(&loopCountOffset, code + 0x28, 4);
    std::memcpy(&loopCallsOffset, code + 0x3A, 4);
    return countOffset == loopCountOffset && callsOffset == loopCallsOffset;
}

bool ReserveSceneStorage(unsigned count) {
    if (count < 1) count = 1;
    if (count <= g_sceneCapacity) return true;
    void* mem = std::realloc(g_sceneStorage, static_cast<size_t>(count) * 2 * sizeof(void*));
    if (!mem) return false;
    g_sceneStorage = static_cast<void**>(mem);
    g_sceneCapacity = count;
    return true;
}

void __fastcall SplitZoom_SceneHook(void* scene, void*, void* display, void* camera) {
    auto nativeRender = reinterpret_cast<NativeSceneMethod>(W2::ResolveVA(W2::VA_GAMESCENE_RENDER));
    DWORD countOffset = 0, callsOffset = 0;
    if (!ReadSceneQueueLayout(countOffset, callsOffset)) {
        nativeRender(scene, display, camera);
        return;
    }

    volatile int& count = W2::Field<int>(scene, countOffset);
    void** calls = &W2::Field<void*>(scene, callsOffset);
    int savedCount = count;

    if (!g_splitZoomInstalled || !g_frameActive || display != g_frameDisplay) {
        if (GetConfig().smoothMotion && savedCount > 0 && savedCount <= 65536) {
            RenderInterpolatedWorldScene(scene, display, camera, calls, savedCount, nativeRender, g_isCavern);
        } else {
            nativeRender(scene, display, camera);
        }
        return;
    }

    if (savedCount < 0 || savedCount > 65536 || !ReserveSceneStorage(static_cast<unsigned>(savedCount))) {
        nativeRender(scene, display, camera);
        return;
    }

    void** saved = g_sceneStorage;
    void** ui = g_sceneStorage + g_sceneCapacity;
    std::memcpy(saved, calls, static_cast<size_t>(savedCount) * sizeof(void*));

    int nWorld = 0;
    int nUI = 0;
    for (int i = 0; i < savedCount; ++i) {
        int type = W2::Field<int32_t>(saved[i], 0);
        // type 1 = bitmap2d, type 3 = sprite2d => screen-space HUD
        // all other types (landscape, fill3d, bitmap3d, sprite3d, lines, polys) => world
        if (type == 1 || type == 3) {
            ui[nUI++] = saved[i];
        } else {
            calls[nWorld++] = saved[i];
        }
    }

    static bool s_loggedScene = false;
    if (!s_loggedScene) {
        s_loggedScene = true;
        Log("SplitZoom_SceneHook active: total=%d nWorld=%d nUI=%d worldScale=%.3fx%.3f uiScale=%.3fx%.3f",
            savedCount, nWorld, nUI, g_worldScaleX, g_worldScaleY, g_uiScaleX, g_uiScaleY);
    }

    // 1. Render all world commands in World coordinate space (with optional 50 Hz -> high-FPS interpolation)
    count = nWorld;
    GetRenderer().SetUIMode(false, 1.0f, 1.0f);
    _ReadWriteBarrier();
    if (GetConfig().smoothMotion) {
        RenderInterpolatedWorldScene(scene, display, camera, calls, nWorld, nativeRender, g_isCavern);
    } else {
        nativeRender(scene, display, camera);
    }
    _ReadWriteBarrier();

    // 2. Render all 2D HUD commands in independent UI coordinate space
    if (nUI > 0) {
        auto cmp = reinterpret_cast<NativeDrawCompare>(W2::ResolveVA(W2::VA_GAMESCENE_COMPARE));
        std::qsort(ui, static_cast<size_t>(nUI), sizeof(void*), cmp);
        UIModeGuard uiGuard(true, static_cast<float>(g_uiScaleX), static_cast<float>(g_uiScaleY));
        for (int i = nUI - 1; i >= 0; --i) {
            void* cmd = ui[i];
            if (W2::Field<int32_t>(cmd, 0) == 1) {
                GetRenderer().DrawBitmap(
                    W2::Field<int32_t>(cmd, 8),
                    W2::Field<int32_t>(cmd, 12),
                    W2::Field<W2::BitmapImage*>(cmd, 16),
                    W2::Field<int32_t>(cmd, 20),
                    W2::Field<int32_t>(cmd, 24),
                    W2::Field<int32_t>(cmd, 28),
                    W2::Field<int32_t>(cmd, 32),
                    W2::Field<int32_t>(cmd, 36));
            } else {
                GetRenderer().DrawSprite(
                    W2::Field<int32_t>(cmd, 8),
                    W2::Field<int32_t>(cmd, 12),
                    W2::Field<int32_t>(cmd, 16),
                    W2::Field<int32_t>(cmd, 20));
            }
        }
    }

    std::memcpy(calls, saved, static_cast<size_t>(savedCount) * sizeof(void*));
    count = savedCount;
    _ReadWriteBarrier();
}

void ApplyPendingZoom() {
    if (g_pendingWorldW > 0 && g_pendingWorldH > 0) {
        int w = g_pendingWorldW;
        int h = g_pendingWorldH;
        g_pendingWorldW = 0;
        g_pendingWorldH = 0;
        PatchW2Resolution(w, h, false);
    }
    if (g_pendingUIStep > 0) {
        g_uiStep = g_pendingUIStep;
        g_pendingUIStep = 0;
        g_mouseRemainder = MouseRemainder{};
    }
}

void AdvanceUIScale() {
    DWORD now = GetTickCount();
    if (!g_uiScaleClockStarted) {
        g_uiScaleLastTick = now;
        g_uiScaleClockStarted = true;
        return;
    }
    DWORD elapsed = now - g_uiScaleLastTick;
    g_uiScaleLastTick = now;
    g_uiCurrentStep = EaseToward(g_uiCurrentStep, static_cast<double>(g_uiStep), elapsed);
}

int __fastcall SplitZoom_FrameHook(void* game, void*) {
    auto nativeRender = reinterpret_cast<NativeVoidMethod>(W2::ResolveVA(W2::VA_GAME_RENDER));
    if (g_frameActive) return 0;

    ApplyPendingZoom();
    if (*W2::PtrAt<int32_t>(W2::VA_GLOBAL_SUSPENDED)) {
        return nativeRender(game);
    }

    g_frameGlobal = W2::Field<void*>(game, 0x5C9C);
    g_frameDisplay = g_frameGlobal ? W2::Field<void*>(g_frameGlobal, 0x04) : nullptr;
    if (!g_frameGlobal || !g_frameDisplay || !GetRenderer().IsInitialized()) {
        return nativeRender(game);
    }

    AdvanceUIScale();

    int px = 0, py = 0, pw = 0, ph = 0;
    GetRenderer().GetPresentRect(px, py, pw, ph);
    if (pw <= 0 || ph <= 0 || g_targetWidth <= 0 || g_targetHeight <= 0) {
        return nativeRender(game);
    }

    g_framePresentH = ph;
    int wph = GetRenderer().GetWorldPresentHeight();
    GetRenderer().SetWaterFillColor(W2::Field<int32_t>(g_frameGlobal, 0x3110));

    g_worldScaleX = static_cast<double>(pw) / static_cast<double>(g_targetWidth);
    g_worldScaleY = (wph > 0) ? (static_cast<double>(wph) / static_cast<double>(g_targetHeight)) : g_worldScaleX;
    double baseScaleX = (g_baseWidth > 0) ? (static_cast<double>(pw) / static_cast<double>(g_baseWidth)) : 1.0;
    double baseScaleY = (g_baseHeight > 0) ? (static_cast<double>(ph) / static_cast<double>(g_baseHeight)) : 1.0;
    g_uiScaleX = (g_uiCurrentStep / 10.0) * baseScaleX;
    g_uiScaleY = (g_uiCurrentStep / 10.0) * baseScaleY;

    W2::Field<int32_t>(g_frameDisplay, W2::OFF_DD_WIDTH) = g_targetWidth;
    W2::Field<int32_t>(g_frameDisplay, W2::OFF_DD_HEIGHT) = g_targetHeight;

    static bool s_loggedFrame = false;
    if (!s_loggedFrame) {
        s_loggedFrame = true;
        Log("SplitZoom_FrameHook active: target=%dx%d base=%dx%d present=%dx%d worldScale=%.3fx%.3f uiScale=%.3fx%.3f",
            g_targetWidth, g_targetHeight, g_baseWidth, g_baseHeight, pw, ph,
            g_worldScaleX, g_worldScaleY, g_uiScaleX, g_uiScaleY);
    }

    g_chatBitmap = nullptr;
    g_directUIDepth = 0;
    GetRenderer().SetUIMode(false, static_cast<float>(g_uiScaleX), static_cast<float>(g_uiScaleY));
    g_frameActive = true;
    _ReadWriteBarrier();

    int result = nativeRender(game);

    _ReadWriteBarrier();
    g_frameActive = false;
    GetRenderer().SetUIMode(false, 1.0f, 1.0f);
    return result;
}

int __fastcall SplitZoom_PresentHook(void* game, void*) {
    if (g_renderBusy || g_frameActive) return 0;
    g_renderBusy = true;
    _ReadWriteBarrier();
    auto nativePresent = reinterpret_cast<NativeVoidMethod>(W2::ResolveVA(W2::VA_DD_GAME_RENDER));
    int result = nativePresent(game);
    _ReadWriteBarrier();
    g_renderBusy = false;
    return result;
}

struct SplitPatch {
    DWORD rva;
    DWORD originalRva;
    const void* hook;
    bool isCall;
    uint8_t saved[5];
    uint8_t replacement[5];
    size_t Size() const { return isCall ? 5 : 4; }
};

#define SZ_CALL(site, target, fn) { (site), (target), reinterpret_cast<const void*>(fn), true, {}, {} }
#define SZ_SLOT(site, target, fn) { (site), (target), reinterpret_cast<const void*>(fn), false, {}, {} }

SplitPatch g_splitPatches[] = {
    SZ_SLOT(0x6B9B8, 0x34830, SplitZoom_PresentHook),
    SZ_CALL(0x468F0, 0x0F330, SplitZoom_SceneHook),
    SZ_CALL(0x07F34, 0x07690, (SplitZoom_LayoutHook<0x07690, 0x74>)),
    SZ_CALL(0x07F42, 0x09330, (SplitZoom_LayoutHook<0x09330, 0x74>)),
    SZ_CALL(0x28715, 0x27E70, (SplitZoom_LayoutHook<0x27E70, 0x74>)),
    SZ_CALL(0x2870E, 0x28220, (SplitZoom_LayoutHook<0x28220, 0x74>)),
    SZ_CALL(0x28707, 0x28340, (SplitZoom_LayoutHook<0x28340, 0x74>)),
    SZ_CALL(0x39CF2, 0x3A500, (SplitZoom_LayoutHook<0x3A500, 0x74>)),
    SZ_CALL(0x5B2AA, 0x5B560, (SplitZoom_LayoutHook<0x5B560, 0x74>)),
    SZ_CALL(0x466C6, 0x46360, SplitZoom_ChatHook),
    SZ_CALL(0x46A44, 0x472A0, (SplitZoom_LayoutHook<0x472A0, 0x5C9C>)),
    SZ_SLOT(0x6B034, 0x3E8D0, SplitZoom_SizeHook),
    SZ_SLOT(0x6B524, 0x3E8D0, SplitZoom_SizeHook),
    SZ_SLOT(0x6BB3C, 0x3E8D0, SplitZoom_SizeHook),
    SZ_SLOT(0x6B99C, 0x342C0, SplitZoom_MouseHook),
};

#undef SZ_CALL
#undef SZ_SLOT

bool g_interpSceneHookInstalled = false;
uint8_t g_interpSceneSaved[5] = {};
uint8_t g_interpSceneRepl[5] = {};

bool InstallSplitZoomHooks() {
    if (g_splitZoomInstalled) return true;
    const Config& cfg = GetConfig();
    if (!cfg.enableZoom) {
        // Still install the standalone scene hook if SmoothMotion is enabled while zooming is off
        if (cfg.smoothMotion && !g_interpSceneHookInstalled) {
            uintptr_t base = W2::ExeBase();
            const DWORD rva = 0x468F0;
            const DWORD origRva = 0x0F330;
            uint8_t expected[5] = {};
            expected[0] = 0xE8;
            uint32_t relOrig = static_cast<uint32_t>(origRva - rva - 5);
            std::memcpy(expected + 1, &relOrig, 4);
            if (std::memcmp(reinterpret_cast<const void*>(base + rva), expected, 5) == 0) {
                std::memcpy(g_interpSceneSaved, expected, 5);
                g_interpSceneRepl[0] = 0xE8;
                uint32_t relHook = reinterpret_cast<uint32_t>(SplitZoom_SceneHook) - static_cast<uint32_t>(base + rva + 5);
                std::memcpy(g_interpSceneRepl + 1, &relHook, 4);
                if (W2::WriteMemory(reinterpret_cast<void*>(base + rva), g_interpSceneRepl, 5)) {
                    g_interpSceneHookInstalled = true;
                    Log("SmoothMotion scene hook installed (standalone).");
                }
            }
        }
        return false;
    }

    uintptr_t base = W2::ExeBase();
    // Verify every patch site matches expected Worms 2 v1.05 EN bytes before writing
    for (SplitPatch& p : g_splitPatches) {
        uint8_t expected[5] = {};
        uint32_t target = p.isCall
            ? static_cast<uint32_t>(p.originalRva - p.rva - 5)
            : static_cast<uint32_t>(base + p.originalRva);
        if (p.isCall) expected[0] = 0xE8;
        std::memcpy(expected + (p.isCall ? 1 : 0), &target, 4);
        if (std::memcmp(reinterpret_cast<const void*>(base + p.rva), expected, p.Size()) != 0) {
            Log("SplitZoom: verification failed at RVA 0x%05lX; disabling SplitZoom.", p.rva);
            return false;
        }
        std::memcpy(p.saved, expected, p.Size());
        uint32_t hookVal = reinterpret_cast<uint32_t>(p.hook);
        if (p.isCall) {
            p.replacement[0] = 0xE8;
            hookVal -= static_cast<uint32_t>(base + p.rva + 5);
        }
        std::memcpy(p.replacement + (p.isCall ? 1 : 0), &hookVal, 4);
    }

    size_t applied = 0;
    for (SplitPatch& p : g_splitPatches) {
        if (!W2::WriteMemory(reinterpret_cast<void*>(base + p.rva), p.replacement, p.Size())) {
            while (applied > 0) {
                SplitPatch& undo = g_splitPatches[--applied];
                W2::WriteMemory(reinterpret_cast<void*>(base + undo.rva), undo.saved, undo.Size());
            }
            return false;
        }
        ++applied;
    }

    g_splitZoomInstalled = true;
    Log("SplitZoom hooks installed (%u sites verified).", static_cast<unsigned>(applied));
    return true;
}

void RemoveSplitZoomHooks(bool processTerminating) {
    if (g_interpSceneHookInstalled) {
        uintptr_t base = W2::ExeBase();
        if (std::memcmp(reinterpret_cast<const void*>(base + 0x468F0), g_interpSceneRepl, 5) == 0) {
            W2::WriteMemory(reinterpret_cast<void*>(base + 0x468F0), g_interpSceneSaved, 5);
        }
        g_interpSceneHookInstalled = false;
    }
    if (!g_splitZoomInstalled) return;
    uintptr_t base = W2::ExeBase();
    for (SplitPatch& p : g_splitPatches) {
        if (std::memcmp(reinterpret_cast<const void*>(base + p.rva), p.replacement, p.Size()) == 0) {
            W2::WriteMemory(reinterpret_cast<void*>(base + p.rva), p.saved, p.Size());
        }
    }
    g_splitZoomInstalled = false;
    if (!processTerminating) {
        std::free(g_sceneStorage);
        g_sceneStorage = nullptr;
        g_sceneCapacity = 0;
    }
}

// =========================================================================
// Hooked DD_Display methods (OpenGL 3.3 backend)
// =========================================================================

void* __fastcall Hook_DD_Display_Ctor(void* self, void*, HINSTANCE /*hInstance*/, HWND hWnd, int width, int height) {
    ResetMotionInterpolator();
    g_ddDisplay = self;

    // Zero entire DD_Display struct (0x26A2C bytes) and install vtable
    std::memset(self, 0, 0x26A2C);
    W2::Field<void*>(self, 0x00) = reinterpret_cast<void*>(W2::ResolveVA(W2::VA_DD_DISPLAY_VTABLE));

    // Recompute resolution now that land.dat/game.dat are guaranteed to be ready
    DetectMapProperties();
    const Config& cfg = GetConfig();
    int desktopW = GetSystemMetrics(SM_CXSCREEN);
    int desktopH = GetSystemMetrics(SM_CYSCREEN);

    if (g_isCavern && cfg.cavernWidth > 0 && cfg.cavernHeight > 0) {
        g_requestedWidth = cfg.cavernWidth;
        g_requestedHeight = cfg.cavernHeight;
    } else if (cfg.width > 0 && cfg.height > 0) {
        g_requestedWidth = cfg.width;
        g_requestedHeight = cfg.height;
    } else {
        g_requestedWidth = desktopW;
        g_requestedHeight = desktopH;
    }

    int targetW = width, targetH = height;
    ComputeTargetResolution(g_requestedWidth, g_requestedHeight, targetW, targetH);
    g_baseWidth = targetW;
    g_baseHeight = targetH;
    g_zoomW = static_cast<double>(targetW);
    g_zoomH = static_cast<double>(targetH);
    g_zoomAspect = (targetW > 0) ? (g_zoomH / g_zoomW) : (480.0 / 640.0);

    PatchW2Resolution(targetW, targetH, true);

    W2::Field<int32_t>(self, W2::OFF_DD_WIDTH)   = targetW;
    W2::Field<int32_t>(self, W2::OFF_DD_HEIGHT)  = targetH;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_X0) = 0;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_Y0) = 0;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_X1) = targetW;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_Y1) = targetH;
    W2::Field<int32_t>(self, W2::OFF_DD_FOCUS_X) = targetW / 2;
    W2::Field<int32_t>(self, W2::OFF_DD_FOCUS_Y) = targetH / 2;
    W2::Field<HWND>(self, W2::OFF_DD_HWND)       = hWnd;

    // Subclass game window for windowed/borderless mouse, resize, and zoom handling
    if (hWnd && !g_origWndProc) {
        g_origWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SubclassedWndProc)));
    }
    if (cfg.enableZoom && cfg.useTouchscreenZoom) {
        InitTouchGestures(hWnd);
    }

    if (!InitializeRenderer(hWnd, targetW, targetH)) {
        MessageBoxA(hWnd,
            "W2-Render failed to initialize OpenGL or Direct3D 9.\nPlease check render.log for details.",
            "W2-Render Error", MB_OK | MB_ICONERROR);
    } else {
        GetRenderer().SetBaseAspectResolution(g_baseWidth, g_baseHeight);
    }

    // Center mouse cleanly in the window client area
    g_windowActive = true;
    KeepGameRunning();
    SetCursorCaptured(hWnd, true);

    Log("DD_Display constructed with %s backend: Base=%dx%d",
        GetRenderer().GetActiveBackendName(), targetW, targetH);
    return self;
}

int __fastcall Hook_PaletteDestroy(void* self, void*, int palId) {
    if (palId < 1 || palId >= 8) return 0;
    auto** palettes = reinterpret_cast<W2::ColourPalette**>(static_cast<uint8_t*>(self) + W2::OFF_DD_PALETTES);
    auto* refCounts = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(self) + W2::OFF_DD_PAL_REFCNT);
    if (!palettes[palId] || refCounts[palId] != 0) return 0;

    auto destroyObj = reinterpret_cast<W2::DestroyObjFn>(W2::ResolveVA(W2::VA_DESTROY_OBJ));
    destroyObj(palettes[palId]);
    palettes[palId] = nullptr;
    return 1;
}

void __fastcall Hook_DD_Display_Destroy(void* self, void*) {
    HWND hWnd = W2::Field<HWND>(self, W2::OFF_DD_HWND);
    StopModalPump(hWnd);
    for (int i = 1; i < 4; ++i) {
        GetRenderer().DestroyLandscape(i);
    }
    using FontDestroyFn = int(__thiscall*)(void*, int);
    auto fontDestroy = reinterpret_cast<FontDestroyFn>(W2::ResolveVA(W2::VA_DD_FONT_DESTROY));
    for (int i = 1; i < 32; ++i) {
        fontDestroy(self, i);
    }
    for (int i = 1; i < 1024; ++i) {
        GetRenderer().DestroySprite(i);
    }
    for (int i = 1; i < 8; ++i) {
        Hook_PaletteDestroy(self, nullptr, i);
    }

    if (hWnd && g_origWndProc) {
        SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
    }

    while (ShowCursor(TRUE) < 0) {}
    ResetMotionInterpolator();
    ResetFrameLimiter();
    GetRenderer().Shutdown();
    g_ddDisplay = nullptr;
}

int __fastcall Hook_DD_IsLost(void*, void*) { return 0; }
int __fastcall Hook_DD_Restore(void*, void*) { return 1; }
int __fastcall Hook_DD_IsBusy(void*, void*) { return 0; }
int __fastcall Hook_DD_SwapScreen(void*, void*) { return 0; }

int __fastcall Hook_PaletteCreate(void* self, void*, int palId, int colorCount) {
    if (palId < 1 || palId >= 8) return 0;
    auto** palettes = reinterpret_cast<W2::ColourPalette**>(static_cast<uint8_t*>(self) + W2::OFF_DD_PALETTES);
    auto* refCounts = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(self) + W2::OFF_DD_PAL_REFCNT);
    if (palettes[palId]) return 0;

    int startIdx = 1;
    int endIdx = 1;
    if (palId == 1) {
        startIdx = 1;
        endIdx = 105;
    } else if (palId == 2) {
        startIdx = 106;
        endIdx = 121;
    } else if (palId == 3) {
        startIdx = 122;
        endIdx = 254;
    } else {
        startIdx = 1;
        endIdx = std::min(254, std::max(1, colorCount));
    }

    auto createObj = reinterpret_cast<W2::CreateNewObjFn>(W2::ResolveVA(W2::VA_CREATE_NEW_OBJ));
    auto palCtor = reinterpret_cast<W2::ColourPaletteCtorFn>(W2::ResolveVA(W2::VA_COLOURPALETTE_CTOR));
    auto* pal = static_cast<W2::ColourPalette*>(createObj(sizeof(W2::ColourPalette)));
    if (!pal) return 0;
    palCtor(pal, startIdx, endIdx);
    palettes[palId] = pal;
    refCounts[palId] = 0;
    return 1;
}

int __fastcall Hook_BankFlush(void* self, void*, int bankId) {
    if (bankId <= 0) return 0;
    GetRenderer().FlushBank(bankId);

    using FontDestroyFn = int(__thiscall*)(void*, int);
    auto fontDestroy = reinterpret_cast<FontDestroyFn>(W2::ResolveVA(W2::VA_DD_FONT_DESTROY));
    auto* fontBanks = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(self) + W2::OFF_DD_FONT_BANK);
    for (int j = 1; j < 32; ++j) {
        if (fontBanks[j] == bankId) {
            fontDestroy(self, j);
        }
    }
    return 1;
}

int __fastcall Hook_SpriteLoadFile(void* self, void*, int palId, int bankId, int spriteId, char* filename, int /*flags*/) {
    if (bankId <= 0 || palId < 1 || palId >= 8 || spriteId < 1 || spriteId >= 1024) return 0;
    auto** palettes = reinterpret_cast<W2::ColourPalette**>(static_cast<uint8_t*>(self) + W2::OFF_DD_PALETTES);
    if (!palettes[palId]) return 0;
    return GetRenderer().LoadSpriteFromFile(palId, bankId, spriteId, filename) ? 1 : 0;
}

void __fastcall Hook_SpriteCreate(void* self, void*, int palId, int bankId, int spriteId, void* stream, int /*flags*/) {
    if (bankId <= 0 || palId < 1 || palId >= 8 || spriteId < 1 || spriteId >= 1024) return;
    auto** palettes = reinterpret_cast<W2::ColourPalette**>(static_cast<uint8_t*>(self) + W2::OFF_DD_PALETTES);
    if (!palettes[palId]) return;
    GetRenderer().LoadSpriteFromStream(palId, bankId, spriteId, stream);
}

int __fastcall Hook_SpriteInfo(void*, void*, int spriteId, uint32_t* speed, int* flags, int* frameCount) {
    return GetRenderer().GetSpriteInfo(spriteId, speed, flags, frameCount) ? 1 : 0;
}

int __fastcall Hook_SpriteDestroy(void*, void*, int spriteId) {
    return GetRenderer().DestroySprite(spriteId) ? 1 : 0;
}

int __fastcall Hook_LandCreate(void*, void*, int landId, W2::BitmapImage* fgMask, W2::BitmapImage* landImg, void* /*minimap*/) {
    return GetRenderer().CreateLandscape(landId, fgMask, landImg) ? 1 : 0;
}

void __fastcall Hook_LandUpdate(void*, void*, int landId, int x0, int y0, int x1, int y1) {
    GetRenderer().UpdateLandscape(landId, x0, y0, x1, y1);
}

int __fastcall Hook_LandDestroy(void*, void*, int landId) {
    return GetRenderer().DestroyLandscape(landId) ? 1 : 0;
}

void __fastcall Hook_DrawGradient(void*, void*, int y, W2::BitmapImage* gradImg) {
    GetRenderer().DrawGradient(y, gradImg);
}

int __fastcall Hook_DrawPoly(void*, void*, int* ptsFp, int count, int colorIdx) {
    GetRenderer().DrawPolygon(ptsFp, count, colorIdx);
    return 1;
}

int __fastcall Hook_DrawLine(void*, void*, int x1Fp, int y1Fp, int x2Fp, int y2Fp, int innerColor, int outlineColor) {
    GetRenderer().DrawLineOutlined(x1Fp, y1Fp, x2Fp, y2Fp, innerColor, outlineColor);
    return 1;
}

int __fastcall Hook_DrawLine0(void*, void*, int x1Fp, int y1Fp, int x2Fp, int y2Fp, int color) {
    GetRenderer().DrawLineSingle(x1Fp, y1Fp, x2Fp, y2Fp, color);
    return 1;
}

int __fastcall Hook_DrawFillRect(void*, void*, int x1, int y1, int x2, int y2, int color) {
    GetRenderer().DrawFillRect(x1, y1, x2, y2, color);
    return 1;
}

void __fastcall Hook_DrawSprite(void* self, void*, int xFp, int yFp, int spriteIdAndFlags, int frameFp) {
    if (g_splitZoomInstalled && g_frameActive && self == g_frameDisplay) {
        uintptr_t callerRva = reinterpret_cast<uintptr_t>(_ReturnAddress()) - W2::ExeBase();
        if (g_directUIDepth > 0 || callerRva == 0x46952) {
            if (callerRva == 0x46952 && g_frameGlobal) {
                // Network indicator icon laid out inline in Game::render
                int w = W2::Field<int32_t>(g_frameGlobal, 0x3114);
                int h = W2::Field<int32_t>(g_frameGlobal, 0x3118);
                xFp += (w / 2 - LogicalExtent(w, g_worldScaleX, g_uiScaleX) / 2) * 65536;
                yFp += (h / 2 - UILogicalHeight(h) / 2) * 65536;
            }
            UIModeGuard uiGuard(true, static_cast<float>(g_uiScaleX), static_cast<float>(g_uiScaleY));
            GetRenderer().DrawSprite(xFp, yFp, spriteIdAndFlags, frameFp);
            return;
        }
    }
    GetRenderer().DrawSprite(xFp, yFp, spriteIdAndFlags, frameFp);
}

int __fastcall Hook_DrawBitmap(void* self, void*, int xFp, int yFp, W2::BitmapImage* img,
                               int sx0, int sy0, int sx1, int sy1, int flags) {
    if (g_splitZoomInstalled && g_frameActive && self == g_frameDisplay) {
        if (img && img == g_chatBitmap) {
            GetRenderer().DrawChatBitmap(img, g_chatTextWidth, GetActiveChatLineHeight(),
                                         static_cast<float>(g_uiScaleX),
                                         static_cast<float>(g_uiScaleY));
            return 1;
        }
        uintptr_t callerRva = reinterpret_cast<uintptr_t>(_ReturnAddress()) - W2::ExeBase();
        if (g_directUIDepth > 0 || callerRva == 0x46A42) {
            UIModeGuard uiGuard(true, static_cast<float>(g_uiScaleX), static_cast<float>(g_uiScaleY));
            GetRenderer().DrawBitmap(xFp, yFp, img, sx0, sy0, sx1, sy1, flags);
            return 1;
        }
    }
    GetRenderer().DrawBitmap(xFp, yFp, img, sx0, sy0, sx1, sy1, flags);
    return 1;
}

void __fastcall Hook_DrawLandscape(void*, void*, int xFp, int yFp, int height, int landIdAndFlags) {
    GetRenderer().DrawLandscape(xFp, yFp, height, landIdAndFlags);
}

int __fastcall Hook_CommitPaletteById(void* self, void*, int palId) {
    if (palId < 1 || palId >= 8) return 0;
    auto** palettes = reinterpret_cast<W2::ColourPalette**>(static_cast<uint8_t*>(self) + W2::OFF_DD_PALETTES);
    if (!palettes[palId]) return 0;
    GetRenderer().SetBasePaletteEntries(palId, palettes[palId]);
    return 1;
}

int __fastcall Hook_CommitPalettePtr(void* self, void*, W2::ColourPalette* pal) {
    if (!pal) return 0;
    auto** palettes = reinterpret_cast<W2::ColourPalette**>(static_cast<uint8_t*>(self) + W2::OFF_DD_PALETTES);
    int group = 0;
    for (int i = 1; i < 8; ++i) {
        if (palettes[i] == pal) {
            group = i;
            break;
        }
    }
    if (group > 0) {
        GetRenderer().SetBasePaletteEntries(group, pal);
    }
    return 1;
}

int __fastcall Hook_SetPaletteEntry(void*, void*, int index, char r, char g, char b) {
    GetRenderer().SetSinglePaletteEntry(
        index,
        static_cast<uint8_t>(r),
        static_cast<uint8_t>(g),
        static_cast<uint8_t>(b));
    return 1;
}

void __fastcall Hook_Flip(void*, void*) {
    const bool suspended = GetRenderer().Flip();
    WaitForFrameLimit(suspended);
}

int __fastcall Hook_DrawFocus(void* self, void*, int xFp, int yFp) {
    int fx = xFp >> 16;
    int fy = yFp >> 16;
    W2::Field<int32_t>(self, W2::OFF_DD_FOCUS_X) = fx;
    W2::Field<int32_t>(self, W2::OFF_DD_FOCUS_Y) = fy;
    GetRenderer().SetFocus(fx, fy);
    return fy;
}

int __fastcall Hook_DrawWindow(void* self, void*, int x0Fp, int y0Fp, int x1Fp, int y1Fp) {
    int w = W2::Field<int32_t>(self, W2::OFF_DD_WIDTH);
    int h = W2::Field<int32_t>(self, W2::OFF_DD_HEIGHT);
    int x0 = std::clamp(x0Fp >> 16, 0, w);
    int y0 = std::clamp(y0Fp >> 16, 0, h);
    int x1 = std::clamp(x1Fp >> 16, 0, w);
    int y1 = std::clamp(y1Fp >> 16, 0, h);

    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_X0) = x0;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_Y0) = y0;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_X1) = x1;
    W2::Field<int32_t>(self, W2::OFF_DD_CLIP_Y1) = y1;
    GetRenderer().SetClipRect(x0, y0, x1, y1);
    return 1;
}

// Smooth GPU fading & lightning flash hook (replaces Game::sub_4464E0 at 0x4464E0)
int __fastcall Hook_GameApplyFade(void* game, void*) {
    int32_t fadeA = W2::Field<int32_t>(game, 0x5C84);
    void* gameGlobal = W2::Field<void*>(game, 0x5C9C);
    if (!gameGlobal) return 0;
    GetRenderer().SetWaterFillColor(W2::Field<int32_t>(gameGlobal, 0x3110));
    int32_t fadeB = W2::Field<int32_t>(gameGlobal, 0x312C);
    int32_t flashWhite = W2::Field<int32_t>(gameGlobal, 0x3128);

    int32_t fadeBlack = (fadeB < fadeA) ? fadeA : fadeB;
    int32_t prevFlash = W2::Field<int32_t>(game, 0x250);
    int32_t prevFade  = W2::Field<int32_t>(game, 0x254);

    if (flashWhite != prevFlash || fadeBlack != prevFade) {
        float fb = std::clamp(static_cast<float>(fadeBlack) / 65536.0f, 0.0f, 1.0f);
        float fw = std::clamp(static_cast<float>(flashWhite) / 65536.0f, 0.0f, 1.0f);
        GetRenderer().SetFadeState(fb, fw);
        W2::Field<int32_t>(game, 0x250) = flashWhite;
        W2::Field<int32_t>(game, 0x254) = fadeBlack;
    }
    return flashWhite;
}

// Worms 2 calls Game::apply_fade (0x4464E0) at the END of Game::render (0x446A4B) because
// 8-bit DirectDraw applies hardware palette fades at scanout/Flip time. True-color GPU
// shaders apply fade/flash during draw calls, so sync fade state BEFORE Game::render draws
// (preventing a 1-frame full-brightness flash on startup before the fade-in from black).
int __fastcall Hook_GameRender(void* game, void*) {
    if (!g_frameActive && game && GetRenderer().IsInitialized() &&
        !*W2::PtrAt<int32_t>(W2::VA_GLOBAL_SUSPENDED)) {
        Hook_GameApplyFade(game, nullptr);
    }
    if (g_splitZoomInstalled) {
        return SplitZoom_FrameHook(game, nullptr);
    }
    auto nativeRender = reinterpret_cast<NativeVoidMethod>(W2::ResolveVA(W2::VA_GAME_RENDER));
    return nativeRender(game);
}

// Improved ColourPalette::insert (0x45A0E0) with nearest-color fallback instead of -1 corruption
int __fastcall Hook_ColourPaletteInsert(W2::ColourPalette* pal, void*, const uint16_t* rgb) {
    if (!pal || !rgb) return 0;
    const int16_t r = static_cast<int16_t>(rgb[0]);
    const int16_t g = static_cast<int16_t>(rgb[1]);
    const int16_t b = static_cast<int16_t>(rgb[2]);

    for (int i = 0; i < pal->usedCount; ++i) {
        int idx = pal->usedList[i];
        if (pal->rgb[idx][0] == r && pal->rgb[idx][1] == g && pal->rgb[idx][2] == b) {
            return idx;
        }
    }

    if (pal->freeCount > 0) {
        pal->freeCount--;
        int idx = pal->freeStack[pal->freeCount];
        pal->usedList[pal->usedCount++] = static_cast<int16_t>(idx);
        pal->rgb[idx][0] = r;
        pal->rgb[idx][1] = g;
        pal->rgb[idx][2] = b;
        pal->dirty = 1;
        return idx;
    }

    int bestIdx = pal->startIndex;
    int64_t bestDist = INT64_MAX;
    for (int i = 0; i < pal->usedCount; ++i) {
        int idx = pal->usedList[i];
        int64_t dr = static_cast<int64_t>(pal->rgb[idx][0]) - r;
        int64_t dg = static_cast<int64_t>(pal->rgb[idx][1]) - g;
        int64_t db = static_cast<int64_t>(pal->rgb[idx][2]) - b;
        int64_t dist = 3 * dr * dr + 6 * dg * dg + db * db;
        if (dist < bestDist) {
            bestDist = dist;
            bestIdx = idx;
        }
    }
    return bestIdx;
}

bool CaptureTrueColorBitmapFromStream(void* w2Stream, TrueColorBitmap& tc,
                                      uint16_t* outNumColors = nullptr,
                                      uint16_t minColorsToCapture = 0) {
    if (!w2Stream) return false;
    auto w2ftell = reinterpret_cast<W2::W2FTellFn>(W2::ResolveVA(W2::VA_FTELL));
    auto w2fseek = reinterpret_cast<W2::W2FSeekFn>(W2::ResolveVA(W2::VA_FSEEK));
    auto w2fread = reinterpret_cast<W2::W2FReadFn>(W2::ResolveVA(W2::VA_FREAD));

    bool captured = false;
    long startPos = w2ftell(w2Stream);
    char sig[4] = {};
    uint32_t len = 0;
    if (w2fread(sig, 4, 1, w2Stream) == 1 &&
        sig[0] == 'I' && sig[1] == 'M' && sig[2] == 'G' && sig[3] == 0x1A &&
        w2fread(&len, 4, 1, w2Stream) == 1) {
        char ch = 1;
        while (ch != 0 && w2fread(&ch, 1, 1, w2Stream) == 1) {}
        uint16_t flags = 0;
        if (w2fread(&flags, 2, 1, w2Stream) == 1) {
            uint16_t bitDepth = flags & 0xFF;
            bool hasPal = (flags & 0x8000) != 0;
            bool isCompressed = (flags & 0x4000) != 0;
            uint16_t numColors = 0;
            bool palOk = true;
            if (hasPal) {
                if (w2fread(&numColors, 2, 1, w2Stream) != 1 || numColors > 255 ||
                    (minColorsToCapture > 0 && numColors < minColorsToCapture)) {
                    palOk = false;
                } else {
                    std::vector<uint8_t> rgb(static_cast<size_t>(numColors) * 3);
                    if (numColors > 0 && w2fread(rgb.data(), 3, numColors, w2Stream) != numColors) {
                        palOk = false;
                    } else {
                        tc.paletteRGBA[0] = 0x00000000u;
                        for (uint16_t i = 0; i < numColors && i + 1 < 256; ++i) {
                            uint8_t r = rgb[i * 3 + 0];
                            uint8_t g = rgb[i * 3 + 1];
                            uint8_t b = rgb[i * 3 + 2];
                            tc.paletteRGBA[i + 1] =
                                (0xFFu << 24) |
                                (static_cast<uint32_t>(b) << 16) |
                                (static_cast<uint32_t>(g) << 8) |
                                static_cast<uint32_t>(r);
                        }
                        if (outNumColors) *outNumColors = numColors;
                    }
                }
            }
            uint16_t w = 0, h = 0;
            if (palOk && hasPal && !isCompressed && bitDepth == 8 &&
                w2fread(&w, 2, 1, w2Stream) == 1 && w2fread(&h, 2, 1, w2Stream) == 1 &&
                w > 0 && h > 0) {
                tc.width = w;
                tc.height = h;
                tc.rawIndices.resize(static_cast<size_t>(w) * h);
                if (w2fread(tc.rawIndices.data(), w, h, w2Stream) == h) {
                    captured = true;
                }
            }
        }
    }
    w2fseek(w2Stream, startPos, SEEK_SET);
    return captured;
}

// Wrapper for gradient.img load_bitmap call (captures original 24-bit RGB palette)
W2::BitmapImage* __cdecl Hook_LoadGradientBitmap(W2::ColourPalette* pal, void* w2Stream) {
    using LoadBmpFn = W2::BitmapImage*(__cdecl*)(W2::ColourPalette*, void*);
    auto origLoadBmp = reinterpret_cast<LoadBmpFn>(W2::ResolveVA(W2::VA_LOAD_BITMAP));

    TrueColorBitmap tc;
    bool captured = CaptureTrueColorBitmapFromStream(w2Stream, tc);

    W2::BitmapImage* bmp = origLoadBmp(pal, w2Stream);
    if (bmp && captured) {
        GetRenderer().RegisterTrueColorBitmap(bmp, std::move(tc));
        Log("Captured true-color 24-bit sky gradient (%dx%d)", bmp->width, bmp->height);
    }
    return bmp;
}

// Wrapper for load_landscape's foreground load_bitmap call (preserves up to 255 landscape colors
// only when the map exceeds Palette 3's available slots)
W2::BitmapImage* __cdecl Hook_LoadLandscapeBitmap(W2::ColourPalette* pal, void* w2Stream) {
    using LoadBmpFn = W2::BitmapImage*(__cdecl*)(W2::ColourPalette*, void*);
    auto origLoadBmp = reinterpret_cast<LoadBmpFn>(W2::ResolveVA(W2::VA_LOAD_BITMAP));

    TrueColorBitmap tc;
    uint16_t numColors = 0;
    const uint16_t minColors = (pal && pal->freeCount > 0)
                                   ? static_cast<uint16_t>(pal->freeCount + 1)
                                   : 1u;
    bool captured = CaptureTrueColorBitmapFromStream(w2Stream, tc, &numColors, minColors);

    W2::BitmapImage* bmp = origLoadBmp(pal, w2Stream);
    if (bmp && captured) {
        GetRenderer().RegisterTrueColorBitmap(bmp, std::move(tc));
        Log("Captured true-color landscape foreground (%dx%d, %u colors)",
            bmp->width, bmp->height, static_cast<unsigned>(numColors));
    }
    return bmp;
}

bool PatchVtableSlot(size_t slotIndex, const void* fn) {
    uintptr_t addr = W2::ResolveVA(W2::VA_DD_DISPLAY_VTABLE) + slotIndex * 4;
    uint32_t ptr = reinterpret_cast<uint32_t>(fn);
    return W2::WriteMemory(reinterpret_cast<void*>(addr), &ptr, 4);
}

void EnableBackgroundSound() {
    if (!GetConfig().backgroundAudio) return;

    // DD_Sound::play duplicates the secondary buffer created for each WAV.
    // Set its focus policy at load time and leave the primary buffer alone.
    constexpr uint8_t kSetFlags[] = { 0xC7, 0x44, 0x24, 0x38 }; // mov [esp+38h], imm32
    constexpr DWORD kOriginalFlags = DSBCAPS_LOCSOFTWARE | DSBCAPS_CTRLFREQUENCY |
                                     DSBCAPS_CTRLPAN | DSBCAPS_CTRLVOLUME;
    const auto* code = W2::PtrAt<uint8_t>(W2::VA_SOUND_LOAD_SET_FLAGS);
    DWORD flags;
    std::memcpy(&flags, code + sizeof(kSetFlags), sizeof(flags));
    if (std::memcmp(code, kSetFlags, sizeof(kSetFlags)) != 0 ||
        (flags & ~DSBCAPS_GLOBALFOCUS) != kOriginalFlags) {
        Log("Background sound skipped: unexpected sound buffer setup.");
        return;
    }
    if (flags & DSBCAPS_GLOBALFOCUS) return;
    if (!W2::PatchDword(W2::VA_SOUND_LOAD_SET_FLAGS + sizeof(kSetFlags), flags | DSBCAPS_GLOBALFOCUS)) {
        Log("Could not enable background sound.");
    }
}

} // namespace

bool InstallHooks() {
    bool ok = true;

    // 1. Direct hooks on DD_Display lifecycle & lost/restore
    ok &= W2::WriteJump(W2::VA_DD_DISPLAY_CTOR,    reinterpret_cast<const void*>(Hook_DD_Display_Ctor));
    ok &= W2::WriteJump(W2::VA_DD_DISPLAY_DESTROY, reinterpret_cast<const void*>(Hook_DD_Display_Destroy));
    ok &= W2::WriteJump(W2::VA_DD_DISPLAY_ISLOST,  reinterpret_cast<const void*>(Hook_DD_IsLost));
    ok &= W2::WriteJump(W2::VA_DD_DISPLAY_RESTORE, reinterpret_cast<const void*>(Hook_DD_Restore));

    // 2. Override DD_Display_VTABLE slots (preserving slot 0 dtor, slot 1 size, slots 2-3, slot 5 palette_pointer, slots 12-17 fonts)
    ok &= PatchVtableSlot(4,  reinterpret_cast<const void*>(Hook_PaletteCreate));
    ok &= PatchVtableSlot(6,  reinterpret_cast<const void*>(Hook_PaletteDestroy));
    ok &= PatchVtableSlot(7,  reinterpret_cast<const void*>(Hook_BankFlush));
    ok &= PatchVtableSlot(8,  reinterpret_cast<const void*>(Hook_SpriteLoadFile));
    ok &= PatchVtableSlot(9,  reinterpret_cast<const void*>(Hook_SpriteCreate));
    ok &= PatchVtableSlot(10, reinterpret_cast<const void*>(Hook_SpriteInfo));
    ok &= PatchVtableSlot(11, reinterpret_cast<const void*>(Hook_SpriteDestroy));
    ok &= PatchVtableSlot(18, reinterpret_cast<const void*>(Hook_LandCreate));
    ok &= PatchVtableSlot(19, reinterpret_cast<const void*>(Hook_LandUpdate));
    ok &= PatchVtableSlot(20, reinterpret_cast<const void*>(Hook_LandDestroy));
    ok &= PatchVtableSlot(21, reinterpret_cast<const void*>(Hook_DrawGradient));
    ok &= PatchVtableSlot(22, reinterpret_cast<const void*>(Hook_DrawPoly));
    ok &= PatchVtableSlot(23, reinterpret_cast<const void*>(Hook_DrawLine));
    ok &= PatchVtableSlot(24, reinterpret_cast<const void*>(Hook_DrawLine0));
    ok &= PatchVtableSlot(25, reinterpret_cast<const void*>(Hook_DrawFillRect));
    ok &= PatchVtableSlot(26, reinterpret_cast<const void*>(Hook_DrawSprite));
    ok &= PatchVtableSlot(27, reinterpret_cast<const void*>(Hook_DrawBitmap));
    ok &= PatchVtableSlot(28, reinterpret_cast<const void*>(Hook_DrawLandscape));
    ok &= PatchVtableSlot(29, reinterpret_cast<const void*>(Hook_CommitPaletteById));
    ok &= PatchVtableSlot(30, reinterpret_cast<const void*>(Hook_CommitPalettePtr));
    ok &= PatchVtableSlot(31, reinterpret_cast<const void*>(Hook_SetPaletteEntry));
    ok &= PatchVtableSlot(32, reinterpret_cast<const void*>(Hook_DD_SwapScreen));
    ok &= PatchVtableSlot(33, reinterpret_cast<const void*>(Hook_Flip));
    ok &= PatchVtableSlot(34, reinterpret_cast<const void*>(Hook_DrawFocus));
    ok &= PatchVtableSlot(35, reinterpret_cast<const void*>(Hook_DrawWindow));
    ok &= PatchVtableSlot(36, reinterpret_cast<const void*>(Hook_DD_IsBusy));

    // 3. Smooth GPU fading / lightning flash hook + pre-frame fade sync
    ok &= W2::WriteJump(W2::VA_GAME_APPLY_FADE, reinterpret_cast<const void*>(Hook_GameApplyFade));
    ok &= W2::WriteJump(W2::VA_DD_GAME_RENDER_CALL, reinterpret_cast<const void*>(Hook_GameRender), 5, true);

    // 4. Nearest-color fallback in ColourPalette::insert
    ok &= W2::WriteJump(W2::VA_COLOURPALETTE_INSERT, reinterpret_cast<const void*>(Hook_ColourPaletteInsert));

    // 5. Capture true 24-bit RGB palette for gradient.img (call site 0x4416EF in Game::initialise)
    ok &= W2::WriteJump(0x004416EF, reinterpret_cast<const void*>(Hook_LoadGradientBitmap), 5, true);

    // 5b. Capture full 255-color landscape foreground palette/pixels (call site 0x4599F5 in load_landscape)
    static const uint8_t kExpectedLandFgCall[5] = { 0xE8, 0xA6, 0x48, 0xFE, 0xFF };
    if (std::memcmp(reinterpret_cast<const void*>(W2::ResolveVA(W2::VA_LOAD_LANDSCAPE_FG_CALL)),
                    kExpectedLandFgCall, sizeof(kExpectedLandFgCall)) == 0) {
        ok &= W2::WriteJump(W2::VA_LOAD_LANDSCAPE_FG_CALL,
                            reinterpret_cast<const void*>(Hook_LoadLandscapeBitmap), 5, true);
    } else {
        Log("TrueColor landscape hook skipped: unexpected bytes at 0x%08X",
            static_cast<unsigned>(W2::VA_LOAD_LANDSCAPE_FG_CALL));
    }

    // 6. Water-rise dynamic resolution clamping hook (9 bytes at 0x4285FE)
    ok &= W2::WriteJump(W2::VA_WATER_RISE_HOOK, reinterpret_cast<const void*>(Hook_W2WaterRise), 9, true);

    // 7. Split Zoom hooks (independent world zoom & Ctrl+UI zoom)
    InstallSplitZoomHooks();

    // 8. Chat font & layout hooks ([Enhance] ChatFont in render.ini)
    InstallChatFontHooks();

    // 9. Keep audio independent of frame presentation when focus changes.
    EnableBackgroundSound();

    // 10. Apply initial resolution patch before Init_Game runs
    DetectMapProperties();
    const Config& cfg = GetConfig();
    int desktopW = GetSystemMetrics(SM_CXSCREEN);
    int desktopH = GetSystemMetrics(SM_CYSCREEN);
    if (g_isCavern && cfg.cavernWidth > 0 && cfg.cavernHeight > 0) {
        g_requestedWidth = cfg.cavernWidth;
        g_requestedHeight = cfg.cavernHeight;
    } else if (cfg.width > 0 && cfg.height > 0) {
        g_requestedWidth = cfg.width;
        g_requestedHeight = cfg.height;
    } else {
        g_requestedWidth = desktopW;
        g_requestedHeight = desktopH;
    }
    int initW = 640, initH = 480;
    ComputeTargetResolution(g_requestedWidth, g_requestedHeight, initW, initH);
    g_baseWidth = initW;
    g_baseHeight = initH;
    g_zoomW = static_cast<double>(initW);
    g_zoomH = static_cast<double>(initH);
    g_zoomAspect = (initW > 0) ? (g_zoomH / g_zoomW) : (480.0 / 640.0);
    PatchW2Resolution(initW, initH, true);

    Log("InstallHooks complete (ok=%d), initial resolution=%dx%d",
        ok ? 1 : 0, initW, initH);
    return ok;
}

void ShutdownHooks(bool processTerminating) {
    RemoveSplitZoomHooks(processTerminating);
    if (!processTerminating) {
        GetRenderer().Shutdown();
    }
}

} // namespace W2Render
