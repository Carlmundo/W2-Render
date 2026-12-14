#include "renderer.h"
#include "gl_renderer.h"
#include "d3d9_renderer.h"
#include "config.h"
#include <cstring>

namespace W2Render {

namespace {

IRenderer* g_activeRenderer = nullptr;
LARGE_INTEGER g_qpcFreq = {};
bool g_qpcInit = false;
double g_nextFrameTicks = 0.0;
bool g_timerPeriodSet = false;
bool g_limiterBackground = false;
using TimePeriodFn = UINT (WINAPI*)(UINT);
TimePeriodFn g_timeEndPeriod = nullptr;
HMODULE g_ownedWinmm = nullptr;
bool g_powerThrottlingConfigured = false;

// Local ABI definitions keep the DLL loadable with the Windows XP SDK/loader.
struct PowerThrottlingState {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
};
using SetProcessInformationFn = BOOL (WINAPI*)(HANDLE, int, LPVOID, DWORD);
constexpr int kProcessPowerThrottling = 4;
constexpr ULONG kPowerThrottlingVersion = 1;
constexpr ULONG kExecutionSpeed = 0x1;
constexpr ULONG kIgnoreTimerResolution = 0x4;

void DisableProcessPowerThrottling() {
    HMODULE kernel = GetModuleHandleA("kernel32.dll");
    auto setInfo = kernel ? reinterpret_cast<SetProcessInformationFn>(
        GetProcAddress(kernel, "SetProcessInformation")) : nullptr;
    if (!setInfo) return; // XP and older Windows versions.

    PowerThrottlingState state = { kPowerThrottlingVersion,
        kExecutionSpeed | kIgnoreTimerResolution, 0 };
    if (!setInfo(GetCurrentProcess(), kProcessPowerThrottling, &state, sizeof(state))) {
        // Older Windows 10 versions do not accept IGNORE_TIMER_RESOLUTION.
        state.ControlMask = kExecutionSpeed;
        if (!setInfo(GetCurrentProcess(), kProcessPowerThrottling, &state, sizeof(state))) {
            Log("Unable to disable process power throttling (err=%lu)", GetLastError());
        }
    }
}

IRenderer* DefaultRendererForConfig() {
    if (GetConfig().rendererApi == RendererAPI::OpenGL ||
        (GetConfig().rendererApi == RendererAPI::Auto && GetConfig().preferredBackend != GLBackendPref::Auto)) {
        return &GLRenderer::Instance();
    }
    return &D3D9Renderer::Instance();
}

} // namespace

IRenderer& GetRenderer() {
    if (!g_activeRenderer) {
        g_activeRenderer = DefaultRendererForConfig();
    }
    return *g_activeRenderer;
}

bool InitializeRenderer(HWND hwnd, int renderWidth, int renderHeight) {
    InitializeFrameTiming();
    const RendererAPI pref = GetConfig().rendererApi;

    if (pref == RendererAPI::OpenGL ||
        (pref == RendererAPI::Auto && GetConfig().preferredBackend != GLBackendPref::Auto)) {
        g_activeRenderer = &GLRenderer::Instance();
        if (GLRenderer::Instance().Initialize(hwnd, renderWidth, renderHeight)) {
            return true;
        }
        Log("OpenGL initialization failed; falling back to Direct3D 9...");
        g_activeRenderer = &D3D9Renderer::Instance();
        return D3D9Renderer::Instance().Initialize(hwnd, renderWidth, renderHeight);
    }

    // Direct3D9 or Auto: prefer Direct3D 9 (9Ex on Vista+, 9 on XP), fall back to OpenGL (3.3 -> 2.0 -> 1.1)
    g_activeRenderer = &D3D9Renderer::Instance();
    if (D3D9Renderer::Instance().Initialize(hwnd, renderWidth, renderHeight)) {
        return true;
    }

    Log("Direct3D 9 initialization failed; falling back to OpenGL...");
    g_activeRenderer = &GLRenderer::Instance();
    return GLRenderer::Instance().Initialize(hwnd, renderWidth, renderHeight);
}

bool IsPresentationSuspended(HWND hwnd) {
    // The game's active/minimized flags are deliberately kept clear of focus
    // changes. Use the actual window state when deciding whether to present.
    if (!hwnd) return false;
    if (IsIconic(hwnd) || !IsWindowVisible(hwnd)) return true;
    return !GetConfig().backgroundRender && GetForegroundWindow() != hwnd;
}

bool FramePresentationState::IsSuspended(HWND hwnd) {
    if (!latched_) {
        suspended_ = IsPresentationSuspended(hwnd);
        latched_ = true;
    }
    return suspended_;
}

void InitializeFrameTiming() {
    if (!g_powerThrottlingConfigured) {
        DisableProcessPowerThrottling();
        g_powerThrottlingConfigured = true;
    }
    if (g_timerPeriodSet) return;

    HMODULE winmm = GetModuleHandleA("winmm.dll");
    if (!winmm) {
        winmm = LoadLibraryA("winmm.dll");
        g_ownedWinmm = winmm;
    }
    if (winmm) {
        auto beginFn = reinterpret_cast<TimePeriodFn>(GetProcAddress(winmm, "timeBeginPeriod"));
        auto endFn = reinterpret_cast<TimePeriodFn>(GetProcAddress(winmm, "timeEndPeriod"));
        if (beginFn && endFn && beginFn(1) == 0) {
            g_timeEndPeriod = endFn;
            g_timerPeriodSet = true;
        }
    }
    if (!g_timerPeriodSet && g_ownedWinmm) {
        FreeLibrary(g_ownedWinmm);
        g_ownedWinmm = nullptr;
    }
}

void WaitForFrameLimit(bool background) {
    // Presentation and the simulation/network pump share a thread. Leave ample
    // headroom above the 50 Hz simulation even with a low user-selected FPS cap.
    const int limitFps = background ? 100 : GetConfig().limitFps;
    if (background != g_limiterBackground) {
        g_nextFrameTicks = 0.0;
        g_limiterBackground = background;
    }
    if (limitFps <= 0) return;

    if (!g_qpcInit) {
        QueryPerformanceFrequency(&g_qpcFreq);
        g_qpcInit = true;
    }
    if (g_qpcFreq.QuadPart <= 0) return;

    InitializeFrameTiming();

    const double frameTicks = static_cast<double>(g_qpcFreq.QuadPart) / static_cast<double>(limitFps);
    LARGE_INTEGER nowLi = {};
    QueryPerformanceCounter(&nowLi);
    double now = static_cast<double>(nowLi.QuadPart);

    if (g_nextFrameTicks <= 0.0 || (now - g_nextFrameTicks) > frameTicks * 2.0) {
        g_nextFrameTicks = now + frameTicks;
        return;
    }

    while (now < g_nextFrameTicks) {
        double remMs = ((g_nextFrameTicks - now) * 1000.0) / static_cast<double>(g_qpcFreq.QuadPart);
        if (remMs > 2.0) {
            // Windows can lower timer resolution for an occluded process. A
            // fixed Sleep(16) can then exceed the entire 20 ms simulation tick.
            Sleep(background ? 1 : static_cast<DWORD>(remMs - 1.5));
        } else if (remMs > 0.25) {
            Sleep(0);
        } else {
            YieldProcessor();
        }
        QueryPerformanceCounter(&nowLi);
        now = static_cast<double>(nowLi.QuadPart);
    }

    g_nextFrameTicks += frameTicks;
    if (now > g_nextFrameTicks + frameTicks) {
        g_nextFrameTicks = now + frameTicks;
    }
}

void ResetFrameLimiter() {
    g_nextFrameTicks = 0.0;
    g_limiterBackground = false;
    if (g_timerPeriodSet) {
        if (g_timeEndPeriod) {
            g_timeEndPeriod(1);
            g_timeEndPeriod = nullptr;
        }
        g_timerPeriodSet = false;
    }
    if (g_ownedWinmm) {
        FreeLibrary(g_ownedWinmm);
        g_ownedWinmm = nullptr;
    }
}

} // namespace W2Render
