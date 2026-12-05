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

namespace {
double clockTicks = 0;
bool coarseTimer = false;
unsigned sleepCalls = 0;
DWORD largestSleep = 0;
unsigned beginCalls = 0, endCalls = 0;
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
UINT WINAPI TestBegin(UINT) { ++beginCalls; return 0; }
UINT WINAPI TestEnd(UINT) { ++endCalls; return 0; }
HMODULE WINAPI TestModule(LPCSTR) { return reinterpret_cast<HMODULE>(1); }
FARPROC WINAPI TestProc(HMODULE, LPCSTR name) {
    return reinterpret_cast<FARPROC>(name[4] == 'B' ? TestBegin : TestEnd);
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
#define LoadLibraryA TestModule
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
    Require(!IsPresentationSuspended(window), "foreground presentation");
    foreground = reinterpret_cast<HWND>(2);
    Require(IsPresentationSuspended(window), "alt-tab without minimizing");
    foreground = window;
    minimized = true;
    Require(IsPresentationSuspended(window), "minimized presentation");
    minimized = false;
    visible = false;
    Require(IsPresentationSuspended(window), "hidden presentation");
    visible = true;
    Require(!IsPresentationSuspended(nullptr), "uninitialized window");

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
}
