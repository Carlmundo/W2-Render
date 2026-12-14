// Standalone regression test. From a Visual Studio x86 developer prompt:
// cl /nologo /std:c++17 /EHsc /MT /W3 /Fe:build/frame_pacing_test.exe /Fo:build/frame_pacing_test.obj tests/frame_pacing_test.cpp
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../src/renderer.h"
#include "../src/gl_renderer.h"
#include "../src/d3d9_renderer.h"
#include "../src/config.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
double clockTicks = 0;
bool coarseTimer = false;
unsigned sleepCalls = 0;
DWORD largestSleep = 0;
unsigned beginCalls = 0, endCalls = 0;
unsigned beginAttempts = 0, moduleLoads = 0, moduleFrees = 0;
bool powerApiAvailable = true, timerModuleLoaded = true, timerApiAvailable = true;
bool timerBeginSucceeds = true;
ULONG supportedPowerMask = 0x5;
std::vector<ULONG> powerMasks;
bool malformedPowerRequest = false;
HWND foreground = reinterpret_cast<HWND>(1);
bool minimized = false, visible = true;

BOOL WINAPI TestFrequency(LARGE_INTEGER* value) { value->QuadPart = 1000000; return TRUE; }
BOOL WINAPI TestCounter(LARGE_INTEGER* value) {
    clockTicks += 100; // Time spent querying the clock / yielding.
    value->QuadPart = static_cast<LONGLONG>(clockTicks);
    return TRUE;
}
void WINAPI TestSleep(DWORD ms) {
    ++sleepCalls;
    if (ms > largestSleep) largestSleep = ms;
    clockTicks += ms ? (coarseTimer ? 15625 : ms * 1000) : 100;
}
UINT WINAPI TestBegin(UINT) {
    ++beginAttempts;
    if (!timerBeginSucceeds) return 1;
    ++beginCalls;
    return 0;
}
UINT WINAPI TestEnd(UINT) { ++endCalls; return 0; }
BOOL WINAPI TestPowerInfo(HANDLE process, int infoClass, LPVOID buffer, DWORD size) {
    ULONG* state = static_cast<ULONG*>(buffer);
    if (process != GetCurrentProcess() || infoClass != 4 || size != 3 * sizeof(ULONG) ||
        state[0] != 1 || state[2] != 0) malformedPowerRequest = true;
    powerMasks.push_back(state[1]);
    return (state[1] & ~supportedPowerMask) == 0;
}
HMODULE WINAPI TestModule(LPCSTR name) {
    return std::strcmp(name, "kernel32.dll") == 0 || timerModuleLoaded
        ? reinterpret_cast<HMODULE>(1) : nullptr;
}
HMODULE WINAPI TestLoad(LPCSTR) {
    ++moduleLoads;
    timerModuleLoaded = true;
    return reinterpret_cast<HMODULE>(1);
}
BOOL WINAPI TestFree(HMODULE) {
    ++moduleFrees;
    timerModuleLoaded = false;
    return TRUE;
}
FARPROC WINAPI TestProc(HMODULE, LPCSTR name) {
    if (std::strcmp(name, "SetProcessInformation") == 0)
        return powerApiAvailable ? reinterpret_cast<FARPROC>(TestPowerInfo) : nullptr;
    if (!timerApiAvailable) return nullptr;
    if (std::strcmp(name, "timeBeginPeriod") == 0) return reinterpret_cast<FARPROC>(TestBegin);
    if (std::strcmp(name, "timeEndPeriod") == 0) return reinterpret_cast<FARPROC>(TestEnd);
    return nullptr;
}
BOOL WINAPI TestIconic(HWND) { return minimized; }
BOOL WINAPI TestVisible(HWND) { return visible; }
HWND WINAPI TestForeground() { return foreground; }

void Require(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
}

// Exercise the production limiter with a deterministic clock and simulated
// coarse background timers, without changing the desktop or creating a GPU.
#define QueryPerformanceFrequency TestFrequency
#define QueryPerformanceCounter TestCounter
#define Sleep TestSleep
#define GetModuleHandleA TestModule
#define LoadLibraryA TestLoad
#define FreeLibrary TestFree
#define GetProcAddress TestProc
#define IsIconic TestIconic
#define IsWindowVisible TestVisible
#define GetForegroundWindow TestForeground
#include "../src/renderer.cpp"

namespace W2Render {
Config& GetConfig() { static Config config; return config; }
void Log(const char*, ...) {}
// Backend initialization is outside this test; abort if it is used accidentally.
GLRenderer& GLRenderer::Instance() { std::abort(); }
D3D9Renderer& D3D9Renderer::Instance() { std::abort(); }
bool GLRenderer::Initialize(HWND, int, int) { std::abort(); }
bool D3D9Renderer::Initialize(HWND, int, int) { std::abort(); }
}

int main() {
    using namespace W2Render;
    HWND window = reinterpret_cast<HWND>(1);
    Require(GetConfig().backgroundRender, "background rendering defaults to on");
    Require(!IsPresentationSuspended(window), "foreground presentation");
    foreground = reinterpret_cast<HWND>(2);
    Require(!IsPresentationSuspended(window), "alt-tab keeps drawing by default");
    GetConfig().backgroundRender = false;
    Require(IsPresentationSuspended(window), "BackgroundRender=0 suspends drawing on alt-tab");
    foreground = window;
    minimized = true;
    Require(IsPresentationSuspended(window), "minimized presentation");
    minimized = false;
    visible = false;
    Require(IsPresentationSuspended(window), "hidden presentation");
    visible = true;
    Require(!IsPresentationSuspended(nullptr), "uninitialized window");

    FramePresentationState frame;
    Require(!frame.IsSuspended(window), "frame begins in foreground");
    foreground = reinterpret_cast<HWND>(2);
    Require(!frame.IsSuspended(window), "focus loss must not change the current frame's state");
    frame.Reset();
    Require(frame.IsSuspended(window), "next frame observes focus loss");
    foreground = window;
    Require(frame.IsSuspended(window), "focus regain must not partly render a suspended frame");
    frame.Reset();
    Require(!frame.IsSuspended(window), "next frame resumes immediately");
    std::puts("PASS: frame-consistent suspension across focus changes");

    powerApiAvailable = false;
    DisableProcessPowerThrottling();
    Require(powerMasks.empty(), "XP path must not call a missing power API");
    powerApiAvailable = true;
    DisableProcessPowerThrottling();
    Require(powerMasks == std::vector<ULONG>{5}, "disable CPU and timer throttling together");
    powerMasks.clear();
    supportedPowerMask = 1;
    DisableProcessPowerThrottling();
    Require(powerMasks == std::vector<ULONG>({5, 1}), "older Windows retries execution-speed flag alone");
    powerMasks.clear();
    supportedPowerMask = 0;
    DisableProcessPowerThrottling();
    Require(powerMasks == std::vector<ULONG>({5, 1}), "unsupported power controls fail safely");
    Require(!malformedPowerRequest, "power API struct, class and masks match the ABI");
    supportedPowerMask = 5;
    powerMasks.clear();
    GetConfig().limitFps = 0;
    InitializeFrameTiming();
    unsigned beforeBegin = beginCalls;
    InitializeFrameTiming();
    Require(beginCalls == beforeBegin && beforeBegin == 1, "request timer resolution once even without an FPS cap");
    Require(powerMasks == std::vector<ULONG>{5}, "power policy configured once per process");
    ResetFrameLimiter();
    Require(beginCalls == endCalls, "initial timer request is balanced");

    // Failed requests must not be paired with timeEndPeriod, and a DLL loaded
    // by the limiter must be freed on both failure and normal shutdown.
    timerModuleLoaded = false;
    timerBeginSucceeds = false;
    InitializeFrameTiming();
    ResetFrameLimiter();
    Require(beginCalls == endCalls && moduleLoads == moduleFrees, "failed timer setup cleans up without ending a failed request");
    timerBeginSucceeds = true;
    timerApiAvailable = false;
    unsigned beforeAttempts = beginAttempts;
    InitializeFrameTiming();
    ResetFrameLimiter();
    Require(beginAttempts == beforeAttempts && moduleLoads == moduleFrees, "missing timer API is safe");
    timerApiAvailable = true;
    InitializeFrameTiming();
    ResetFrameLimiter();
    Require(beginCalls == endCalls && moduleLoads == moduleFrees, "owned timer DLL released after successful setup");
    timerModuleLoaded = true;
    std::puts("PASS: power policy, Windows 10 fallback, XP compatibility, timer initialization and cleanup");

    for (bool coarse : {false, true}) {
        for (int cap : {0, 25, 60, 144}) {
            ResetFrameLimiter();
            GetConfig().limitFps = cap;
            coarseTimer = coarse;
            largestSleep = 0;
            WaitForFrameLimit(true);
            double start = clockTicks;
            for (int frame = 0; frame < 100; ++frame) {
                double before = clockTicks;
                WaitForFrameLimit(true);
                Require(clockTicks - before < 20000, "background wait must fit within a simulation tick");
            }
            double elapsedMs = (clockTicks - start) / 1000;
            Require(elapsedMs >= 990 && elapsedMs < 1020, "100 Hz background pacing regardless of configured cap");
            Require(largestSleep <= 1, "background must not request long sleeps");
            std::printf("PASS: background cap=%d, coarse=%d, 100 frames=%.1f ms\n", cap, coarse, elapsedMs);
        }
    }

    ResetFrameLimiter();
    coarseTimer = false;
    GetConfig().limitFps = 25;
    WaitForFrameLimit(false);
    double start = clockTicks;
    WaitForFrameLimit(false);
    Require(clockTicks - start >= 39000, "foreground honors configured cap");
    start = clockTicks;
    WaitForFrameLimit(true);
    Require(clockTicks - start < 1000, "alt-tab discards foreground deadline");
    start = clockTicks;
    WaitForFrameLimit(false);
    Require(clockTicks - start < 1000, "restoring discards background deadline");

    // A slow frame should return promptly so the simulation can catch up.
    clockTicks += 1000000;
    start = clockTicks;
    WaitForFrameLimit(false);
    Require(clockTicks - start < 1000, "no extra wait after a slow frame");
    GetConfig().limitFps = 0;
    unsigned beforeSleeps = sleepCalls;
    WaitForFrameLimit(false);
    Require(sleepCalls == beforeSleeps, "foreground unlimited does not wait");
    ResetFrameLimiter();
    Require(beginCalls == endCalls, "balanced timer resolution requests");
    std::puts("PASS: foreground caps, focus transitions, slow frames, timer cleanup");

    // A visible window on another monitor should keep the same frame deadline
    // across focus changes, even when the configured cap is below 100 Hz.
    GetConfig().backgroundRender = true;
    GetConfig().limitFps = 25;
    frame.Reset();
    WaitForFrameLimit(frame.IsSuspended(window));
    for (HWND active : {reinterpret_cast<HWND>(2), window}) {
        foreground = active;
        frame.Reset();
        Require(!frame.IsSuspended(window), "BackgroundRender keeps a visible window drawing");
        start = clockTicks;
        WaitForFrameLimit(frame.IsSuspended(window));
        Require(clockTicks - start >= 39000 && clockTicks - start < 41000,
                "BackgroundRender preserves the 25 FPS cap across focus changes");
    }
    foreground = reinterpret_cast<HWND>(2);
    minimized = true;
    Require(IsPresentationSuspended(window), "BackgroundRender still skips minimized windows");
    minimized = false;
    visible = false;
    Require(IsPresentationSuspended(window), "BackgroundRender still skips hidden windows");
    visible = true;
    Require(!IsPresentationSuspended(window), "restoring without focus resumes drawing");
    ResetFrameLimiter();
    std::puts("PASS: BackgroundRender visibility and frame pacing");
}
