// Standalone regression & performance test for 255-cluster explosion paths.
// From a Visual Studio x86 developer prompt:
// cl /nologo /O2 /std:c++17 /EHsc /MT /W3 /arch:IA32 /Fe:build/cluster_perf_test.exe /Fo:build/cluster_perf_test.obj tests/cluster_perf_test.cpp
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../src/renderer.h"
#include "../src/config.h"
#include "../src/w2_abi.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

struct FakeGame {
    uint8_t pad[0x48];
    uint32_t tickMs;
    uint8_t pad2[0x5C9C - 0x4C];
    void* global;
};

FakeGame g_fakeGame = {};
void* g_fakeGamePtr = &g_fakeGame;
LARGE_INTEGER g_testQpc = {};

BOOL WINAPI TestQpf(LARGE_INTEGER* out) {
    out->QuadPart = 1000000;
    return TRUE;
}
BOOL WINAPI TestQpc(LARGE_INTEGER* out) {
    *out = g_testQpc;
    return TRUE;
}

class StubRenderer final : public W2Render::IRenderer {
public:
    bool Initialize(HWND, int, int) override { return true; }
    void Shutdown() override {}
    bool IsInitialized() const override { return true; }
    const char* GetActiveBackendName() const override { return "Stub"; }
    void SetBaseAspectResolution(int, int) override {}
    void SetLogicalResolution(int, int) override {}
    void SetWaterClamped(bool) override {}
    void SetWaterFillColor(int) override {}
    int GetWorldPresentHeight() const override { return 480; }
    void OnWindowResized(int, int) override {}
    void ToggleWindowedBorderless() override {}
    W2Render::DisplayMode GetActiveDisplayMode() const override { return W2Render::DisplayMode::Windowed; }
    HWND GetHwnd() const override { return nullptr; }
    int GetRenderWidth() const override { return 640; }
    int GetRenderHeight() const override { return 480; }
    int GetClientWidth() const override { return 640; }
    int GetClientHeight() const override { return 480; }
    void GetPresentRect(int& x, int& y, int& w, int& h) const override { x = y = 0; w = 640; h = 480; }
    void SetUIMode(bool, float, float) override {}
    bool IsUIMode() const override { return false; }
    float GetUIScaleX() const override { return 1.0f; }
    float GetUIScaleY() const override { return 1.0f; }
    void SetWorldSubpixelOffset(float dx, float dy) override { subX = dx; subY = dy; }
    bool UsesWorldOffscreenTarget() const override { return offscreen; }
    void SetFocus(int, int) override {}
    void SetClipRect(int, int, int, int) override {}
    void SetBasePaletteEntries(int, const W2::ColourPalette*) override {}
    void SetSinglePaletteEntry(int, uint8_t, uint8_t, uint8_t) override {}
    void SetFadeState(float, float) override {}
    void RegisterTrueColorBitmap(W2::BitmapImage*, W2Render::TrueColorBitmap&&) override {}
    void UnregisterTrueColorBitmap(W2::BitmapImage*) override {}
    bool LoadSpriteFromStream(int, int, int, void*) override { return true; }
    bool LoadSpriteFromFile(int, int, int, const char*) override { return true; }
    bool GetSpriteInfo(int, uint32_t*, int*, int*) const override { return true; }
    bool DestroySprite(int) override { return true; }
    void FlushBank(int) override {}
    bool CreateLandscape(int, W2::BitmapImage*, W2::BitmapImage*) override { return true; }
    void UpdateLandscape(int, int, int, int, int) override {}
    bool DestroyLandscape(int) override { return true; }
    void DrawSprite(int, int, int, int) override {}
    void DrawBitmap(int, int, W2::BitmapImage*, int, int, int, int, int) override {}
    void DrawChatBitmap(W2::BitmapImage*, int, int, float, float) override {}
    void DrawLandscape(int, int, int, int) override {}
    void DrawGradient(int, W2::BitmapImage*) override {}
    void DrawFillRect(int, int, int, int, int) override {}
    void DrawLineSingle(int, int, int, int, int) override {}
    void DrawLineOutlined(int, int, int, int, int, int) override {}
    void DrawPolygon(const int*, int, int) override {}
    bool Flip() override { return false; }

    bool offscreen = true;
    float subX = 0.0f;
    float subY = 0.0f;
};

StubRenderer g_stubRenderer;

struct SpriteCmd {
    int32_t type = 4;
    int32_t depth = 0;
    int32_t pad2 = 0;
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
    int32_t pad3 = 0;
    int32_t idAndFlags = 0;
    int32_t frameFp = 0;
};

struct LineCmd {
    int32_t type = 6;
    int32_t pad1 = 0;
    int32_t count = 0;
    int32_t color = 0;
    int32_t pts[6] = {};
};

std::vector<int32_t> g_observedX;
std::vector<int32_t> g_observedY;
int32_t g_observedCamX, g_observedCamY;

void __fastcall CaptureRenderCallback(void* scene, void*, void*, void* camera) {
    g_observedCamX = W2::Field<int32_t>(camera, 0);
    g_observedCamY = W2::Field<int32_t>(camera, 4);
    auto* calls = static_cast<std::vector<void*>*>(scene);
    g_observedX.clear();
    g_observedY.clear();
    for (void* cmd : *calls) {
        int32_t type = W2::Field<int32_t>(cmd, 0);
        if (type == 0) {
            // GameScene truncates fill edges, while the backends round sprite positions.
            g_observedX.push_back(W2::Field<int32_t>(cmd, 0x0C) >> 16);
            g_observedY.push_back(W2::Field<int32_t>(cmd, 0x10) >> 16);
        } else if (type == 4) {
            g_observedX.push_back(W2::Field<int32_t>(cmd, 0x0C));
            g_observedY.push_back(W2::Field<int32_t>(cmd, 0x10));
        } else if (type == 6) {
            g_observedX.push_back(W2::Field<int32_t>(cmd, 0x10));
            g_observedY.push_back(W2::Field<int32_t>(cmd, 0x14));
        } else if (type == 7) {
            for (int i = 0; i < W2::Field<int32_t>(cmd, 0x08); ++i) {
                g_observedX.push_back(W2::Field<int32_t>(cmd, 0x14 + i * 12));
                g_observedY.push_back(W2::Field<int32_t>(cmd, 0x18 + i * 12));
            }
        }
    }
}

} // namespace

namespace W2 {
template <typename T>
T* FakePtrAt(uintptr_t) {
    return reinterpret_cast<T*>(&g_fakeGamePtr);
}
} // namespace W2

#define QueryPerformanceFrequency TestQpf
#define QueryPerformanceCounter TestQpc
#define PtrAt FakePtrAt
#include "../src/motion_interp.cpp"
#undef QueryPerformanceFrequency
#undef QueryPerformanceCounter
#undef PtrAt

namespace W2Render {
Config& GetConfig() {
    static Config cfg;
    return cfg;
}
void Log(const char*, ...) {}
IRenderer& GetRenderer() { return g_stubRenderer; }
} // namespace W2Render

void TestDirtyRectCoalescing() {
    using namespace W2Render;

    // 1. 255 overlapping Mortar/Super Banana craters in a blast zone -> 1 merged rect
    DirtyRectQueue q;
    for (int i = 0; i < 255; ++i) {
        int cx = 500 + (i % 16) * 10;
        int cy = 300 + (i / 16) * 8;
        q.Add(cx - 32, cy - 32, cx + 32, cy + 32, 1920, 696);
    }
    Require(q.IsDirty() && !q.IsDirtyAll(), "255 localized craters should stay localized");
    Require(q.Rects().size() == 1, "255 overlapping craters must coalesce into 1 rect");
    const DirtyRect& r = q.Rects()[0];
    Require(r.x0 == 468 && r.y0 == 268 && r.x1 == 682 && r.y1 == 452, "merged bounds exact");

    // 2. Two distant craters remain 2 small rects
    q.Clear();
    q.Add(10, 10, 60, 60, 1920, 696);
    q.Add(1800, 600, 1850, 650, 1920, 696);
    Require(!q.IsDirtyAll() && q.Rects().size() == 2, "distant craters stay disjoint");

    // 3. Many scattered craters cap at <= kMaxRects or dirtyAll
    q.Clear();
    for (int i = 0; i < 64; ++i) {
        int x = (i * 29) % 1880;
        int y = (i * 103) % 660;
        q.Add(x, y, x + 20, y + 20, 1920, 696);
    }
    Require(q.IsDirty(), "scattered craters mark dirty");
    Require(q.IsDirtyAll() || static_cast<int>(q.Rects().size()) <= DirtyRectQueue::kMaxRects,
            "dirty rect count bounded");

    // 4. Out-of-bounds clamping & empty rejection
    q.Clear();
    q.Add(-50, -50, -10, -10, 1920, 696);
    Require(!q.IsDirty(), "completely out-of-bounds rect ignored");
    q.Add(-20, 10, 30, 50, 1920, 696);
    Require(q.Rects().size() == 1 && q.Rects()[0].x0 == 0 && q.Rects()[0].x1 == 30, "clamped to landscape edge");

    std::puts("PASS: DirtyRectQueue coalescing (255 craters -> 1 rect, disjoint & bounded)");
}

void TestMotionCadence() {
    using namespace W2Render;
    GetConfig().smoothMotion = true;
    g_stubRenderer.offscreen = true;
    constexpr int px = 65536;
    SpriteCmd sprite;
    sprite.idAndFlags = 42;
    std::vector<void*> calls = { &sprite };
    auto render = [&](int elapsedUs, int tickMs) {
        g_testQpc.QuadPart = 1000000 + elapsedUs;
        g_fakeGame.tickMs = 1000 + tickMs;
        sprite.x = tickMs * px;
        int32_t cam[4] = { 0, -sprite.x, 0, px };
        RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), 1,
                                     reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));
    };

    // Move both axes at 1 px/ms. At 30 Hz some renders span two simulation ticks.
    for (int fps : { 30, 60, 120, 144 }) {
        ResetMotionInterpolator();
        for (int frame = 0; frame <= fps; ++frame) {
            const int us = frame * 1000000 / fps;
            render(us, us / 20000 * 20);
            const int expected = std::lround(std::max(0, us - 20000) * (px / 1000.0));
            // Rounding the 16.16 interpolation fraction over 40 px costs at most 20 units.
            Require(std::abs(g_observedX[0] - expected) <= 20 && std::abs(g_observedCamY + expected) <= 20,
                    "sprite and camera should follow render time with a steady one-tick delay");
        }
    }

    render(1510000, 1120);
    Require(g_observedX[0] == 1120 * px && g_observedCamY == -1120 * px, "snap after a long stall");
    render(1540000, 1140);
    Require(g_observedX[0] == 1130 * px && g_observedCamY == -1130 * px, "resume from the new tick clock");
    std::puts("PASS: SmoothMotion cadence at 30, 60, 120 and 144 Hz and stall recovery");
}

void TestCameraConfinement() {
    using namespace W2Render;
    GetConfig().smoothMotion = true;
    constexpr int px = 65536;
    constexpr int maxY = 856 * px;
    constexpr int screenH = 480;
    alignas(4) uint8_t global[0x9DD0] = {};
    g_fakeGame.global = global;
    W2::Field<int>(global, 0x9DC0) = 2 * px;
    W2::Field<int>(global, 0x9DC4) = 1918 * px;
    W2::Field<int>(global, 0x9DC8) = 2 * px;
    W2::Field<int>(global, 0x9DCC) = maxY;
    W2::Field<int>(global, 0x3118) = screenH;
    SpriteCmd sprite;
    sprite.x = 100 * px;
    std::vector<void*> calls = { &sprite };
    auto render = [&](int x, int y, int tick, int elapsed, bool cavern = true) {
        int32_t cam[4] = { x, y, 0, px };
        g_fakeGame.tickMs = 1000 + tick * 20;
        g_testQpc.QuadPart = 1000000 + tick * 20000 + elapsed;
        RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), 1,
                                     reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback), cavern);
        Require(cam[0] == x && cam[1] == y && sprite.x == 100 * px, "native camera and sprite restored");
    };

    for (bool offscreen : { true, false }) {
        g_stubRenderer.offscreen = offscreen;
        for (int center : { 960, 322, 1598 }) {
            ResetMotionInterpolator();
            W2::Field<int>(global, 0x3114) = center == 960 ? 1916 : 640;
            // Native confinement corrects the rounded pixel, leaving a changing remainder.
            int edge = center * px;
            render(edge - px / 4, 400 * px, 0, 0);
            render(edge + px / 4, 401 * px, 1, 0);
            render(edge + px / 4, 401 * px, 1, 5000);
            Require(g_observedCamX == edge && g_stubRenderer.subX == 0 && g_observedX[0] == sprite.x,
                    "cavern wall must stay fixed between ticks");
            Require(g_observedCamY == 400 * px + px / 4, "vertical pan stays smooth at side wall");
        }
    }
    g_stubRenderer.offscreen = true;
    ResetMotionInterpolator();
    W2::Field<int>(global, 0x3114) = 641;
    W2::Field<int>(global, 0x3118) = 854;
    const int left = 322 * px + px / 2;
    render(left - px / 4, 429 * px + px / 4, 0, 0);
    Require(g_observedCamX == left && g_observedCamY == 429 * px, "odd width and full height");
    render(left + 3 * px, 429 * px, 1, 0);
    render(left + 3 * px, 429 * px, 1, 5000);
    Require(g_observedCamX == left + 3 * px / 4 && g_stubRenderer.subX == 0.25f,
            "smooth pan away from wall");
    W2::Field<int>(global, 0x3114) = 1916;
    render(left + 3 * px, 429 * px, 1, 10000);
    Require(g_observedCamX == 960 * px, "zoom out between ticks uses live bounds");

    ResetMotionInterpolator();
    W2::Field<int>(global, W2::OFF_VIEWPORT_HEIGHT) = screenH;
    render(960 * px + px / 4, 429 * px + px / 4, 0, 0, false);
    Require(g_stubRenderer.subX == 0.25f && g_stubRenderer.subY == 0.25f,
            "open maps retain subpixel motion away from the vertical limits");

    // Closing chat moves the display focus up immediately. With the mouse
    // holding the camera at the bottom, the world must stay fixed on screen.
    W2::Field<int>(global, W2::OFF_VIEWPORT_WIDTH) = 640;
    for (bool cavern : { false, true }) {
        W2::Field<int>(global, W2::OFF_MIN_Y_FP) = (cavern ? 2 : -2046) * px;
        for (bool offscreen : { true, false }) {
            g_stubRenderer.offscreen = offscreen;
            ResetMotionInterpolator();
            for (int tick = 0; tick <= 2; ++tick) {
                const int chatRows = 24 - 12 * tick;
                const int height = screenH - chatRows;
                W2::Field<int>(global, W2::OFF_VIEWPORT_HEIGHT) = height;
                const int focusY = chatRows + height / 2;
                const int y = maxY - height * px / 2 + (tick == 1 ? px / 4 : 0);
                for (int elapsed : { 0, 5000, 15000 }) {
                    render((960 + 4 * tick) * px, y, tick, elapsed, cavern);
                    Require(focusY * px + maxY - g_observedCamY == screenH * px &&
                            g_stubRenderer.subY == 0 && g_observedY[0] == sprite.y,
                            "bottom edge stays fixed as chat scrolls up");
                }
            }
            Require(g_observedCamX == 967 * px, "horizontal pan stays smooth while chat closes");
            const int bottom = maxY - screenH * px / 2;
            render(968 * px, bottom - 4 * px, 3, 10000, cavern);
            Require(g_observedCamY == bottom - 2 * px, "smooth pan away from the bottom after chat closes");
        }
    }
    g_stubRenderer.offscreen = true;
    g_fakeGame.global = nullptr;
    std::puts("PASS: SmoothMotion camera confinement and chat scrolling");
}

void TestProjectileTrail() {
    using namespace W2Render;
    GetConfig().smoothMotion = true;
    ResetMotionInterpolator();
    constexpr int px = 65536;
    int32_t cam[4] = { 0, 0, 0, px };
    SpriteCmd missile;
    missile.depth = 0x50003;
    missile.idAndFlags = 471;
    missile.x = 210 * px;
    missile.y = 140 * px;
    SpriteCmd older = missile;
    older.depth = 0x60000;
    older.idAndFlags = 629;
    // The missile will also pass through a different puff's previous position.
    SpriteCmd crossing = older;
    crossing.x = 242 * px;
    crossing.y = 164 * px;
    crossing.frameFp = 5242;
    std::vector<void*> calls = { &missile, &older, &crossing };
    auto render = [&](int tick, int elapsed) {
        g_fakeGame.tickMs = 1000 + tick * 20;
        g_testQpc.QuadPart = 1000000 + tick * 20000 + elapsed;
        RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), static_cast<int>(calls.size()),
                                     reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));
    };
    render(0, 0);

    // Two new puffs are emitted at the same position. The previous puff drifts away.
    missile.x += 32 * px;
    missile.y += 24 * px;
    SpriteCmd puff = older;
    puff.x = missile.x;
    puff.y = missile.y;
    SpriteCmd second = puff;
    older.x -= px;
    older.frameFp = 5242;
    crossing.y += px;
    crossing.frameFp += 5242;
    calls = { &puff, &older, &missile, &second, &crossing };
    render(1, 0);
    Require(g_observedX[0] == 210 * px && g_observedY[0] == 140 * px,
            "fresh exhaust must not appear a tick ahead of the missile");
    render(1, 10000);
    Require(g_observedX[2] == 226 * px && g_observedY[2] == 152 * px, "missile stays interpolated");
    for (int i : { 0, 3 }) {
        Require(g_observedX[i] == g_observedX[2] && g_observedY[i] == g_observedY[2],
                "both new puffs follow the interpolated missile");
    }
    Require(g_observedX[1] == 210 * px - px / 2 && g_observedY[1] == 140 * px,
            "previous exhaust retains its own drift");
    Require(g_observedY[4] == 164 * px + px / 2, "fresh exhaust must not steal a nearby puff's match");
    Require(missile.x == 242 * px && missile.y == 164 * px && puff.x == missile.x && puff.y == missile.y &&
            second.x == missile.x && second.y == missile.y, "projectile and trail commands restored");

    // Missing the next render leaves an extra puff halfway along the path,
    // already one animation step old and displaced by one pixel of drift.
    puff.frameFp = second.frameFp = 2 * 5242;
    older.frameFp += 2 * 5242;
    crossing.frameFp += 2 * 5242;
    SpriteCmd intermediate = puff;
    intermediate.x += 15 * px;
    intermediate.y += 12 * px;
    intermediate.frameFp = 5242;
    missile.x += 32 * px;
    missile.y += 24 * px;
    SpriteCmd newest = puff;
    newest.x = missile.x;
    newest.y = missile.y;
    newest.frameFp = 0;
    calls.push_back(&intermediate);
    calls.push_back(&newest);
    render(3, 0);
    Require(g_observedX[2] == 258 * px && g_observedY[2] == 176 * px &&
            g_observedX[5] == g_observedX[2] - px && g_observedY[5] == g_observedY[2],
            "the missile has reached the skipped tick's puff and the puff keeps its drift");
    render(3, 10000);
    Require(g_observedX[5] < g_observedX[2] && g_observedY[5] < g_observedY[2] &&
            g_observedX[6] == g_observedX[2] && g_observedY[6] == g_observedY[2],
            "intermediate exhaust trails the missile while the latest puff follows it");
    std::puts("PASS: SmoothMotion projectile trails");
}

void TestMotionMatching() {
    using namespace W2Render;
    constexpr int px = 65536;
    int32_t cam[4] = { 0, 0, 0, px };
    TickSnapshot prev, curr;
    auto matches = [&](void* a, void* b) {
        CaptureSnapshot(cam, &a, 1, prev);
        CaptureSnapshot(cam, &b, 1, curr);
        MatchSnapshots(prev, curr);
        return curr.items[0].hasPrev != 0;
    };

    // Native fill3d is eight words. The next draw command can change independently.
    int32_t fill[] = { 0, 0x160004, 10, 0, 100 * px, 640 * px, 144 * px, 0, 9 };
    int32_t rising[] = { 0, 0x160004, 10, 0, 99 * px, 640 * px, 143 * px, 0, 4 };
    Require(matches(fill, rising), "water fill must use its own colour");
    rising[8] = fill[8];
    rising[2] = 11;
    Require(!matches(fill, rising), "different fill colours stay separate");
    rising[2] = 10;
    rising[1] = 0x20001;
    Require(!matches(fill, rising), "water layers stay separate");
    rising[1] = fill[1];
    rising[5] += 100 * px;
    Require(!matches(fill, rising), "a distant second corner cannot stretch a fill");

    SpriteCmd a, b;
    b.x = 12 * px;
    a.depth = b.depth = 0x40000;
    a.idAndFlags = b.idAndFlags = 500;
    a.frameFp = 0xC000;
    b.frameFp = 0x10000;
    Require(matches(&a, &b), "aircraft continue through a full animation cycle");
    a.frameFp = 0xF000;
    b.frameFp = 0x0400;
    a.depth = b.depth = 0x50001;
    a.idAndFlags = b.idAndFlags = 471;
    Require(matches(&a, &b), "projectile heading can cross zero");
    a.idAndFlags = 462;
    b.idAndFlags = 465 | 0x40000;
    Require(matches(&a, &b), "pigeon changes speed and facing");
    a.idAndFlags = 466;
    b.idAndFlags = 467;
    Require(matches(&a, &b), "alternating flying sheep sprites");
    b.idAndFlags = 471;
    Require(!matches(&a, &b), "unrelated projectiles stay separate");
    a.depth = b.depth = 0xB0004;
    a.frameFp = b.frameFp = 0;
    a.idAndFlags = 18;
    b.idAndFlags = 20;
    Require(matches(&a, &b), "flying worm variant changes");
    Require(curr.items[0].prevX == a.x, "flying worm interpolates X");
    a.idAndFlags = 37;
    b.idAndFlags = 38;
    Require(matches(&a, &b), "worm walks onto a slope");
    Require(curr.items[0].prevX == b.x, "walking worm must not interpolate stride-anchor X");
    a.idAndFlags = 115;
    b.idAndFlags = 116;
    Require(matches(&a, &b), "worm blowtorches across angle sprites");
    Require(curr.items[0].prevX == b.x, "blowtorch worm must not interpolate stride-anchor X");
    a.idAndFlags = b.idAndFlags = 6;
    a.depth = 0x16FFFF;
    b.depth = 0x16FFFE;
    Require(!matches(&a, &b), "crossing debris cannot swap tracks");
    std::puts("PASS: SmoothMotion water layers, animation cycles and sprite variants");
}

void TestStrideAnchoredWorm() {
    using namespace W2Render;
    GetConfig().smoothMotion = true;
    constexpr int px = 65536;
    int32_t cam[4] = { 0, 0, 0, px };

    for (int baseSprite : { 37, 115 }) {
        ResetMotionInterpolator();
        SpriteCmd worm;
        worm.depth = 0xB0004;
        worm.x = 200 * px;
        worm.y = 100 * px;
        worm.idAndFlags = baseSprite;
        worm.frameFp = 0xF5C0; // last tick before 0x10000 stride wrap
        std::vector<void*> calls = { &worm };

        auto render = [&](int tick, int elapsedUs) {
            g_fakeGame.tickMs = 1000 + tick * 20;
            g_testQpc.QuadPart = 1000000 + tick * 20000 + elapsedUs;
            RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), 1,
                                         reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));
        };

        render(0, 0);

        // Next tick wraps frameFp past 0x10000, jumps walkAnchorX forward by 9 px,
        // steps Y continuously by -2 px on a slope, and switches slope/angle variant.
        worm.x = 209 * px;
        worm.y = 98 * px;
        worm.idAndFlags = baseSprite + 1;
        worm.frameFp = 0x1051C;

        render(1, 0); // alpha = 0.0
        Require(g_observedX[0] == 209 * px && g_observedY[0] == 100 * px,
                "stride wrap must keep frame 0 at new anchor X while interpolating Y");

        render(1, 10000); // alpha = 0.5
        Require(g_observedX[0] == 209 * px && g_observedY[0] == 99 * px,
                "mid-tick render after stride wrap keeps anchor X fixed and Y halfway");
        Require(worm.x == 209 * px && worm.y == 98 * px, "worm command restored verbatim");
    }

    std::puts("PASS: SmoothMotion stride-anchored walking and blowtorch animations");
}

void TestSceneChanges() {
    using namespace W2Render;
    ResetMotionInterpolator();
    constexpr int px = 65536;
    g_stubRenderer.offscreen = true;
    int32_t cam[4] = { px / 4, 0, 0, px };
    SpriteCmd moving;
    moving.idAndFlags = 42;
    int32_t hud[] = { 3, 1, 80 * px, 50 * px, 30, 0 };
    int32_t fill[] = { 0, 0x20001, 10, 100 * px, 0, 640 * px, 40 * px, 0 };
    std::vector<void*> calls = { &moving };
    auto render = [&](int elapsed) {
        g_testQpc.QuadPart = 1000000 + elapsed;
        g_fakeGame.tickMs = 1000 + (elapsed / 20000) * 20;
        RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), static_cast<int>(calls.size()),
                                     reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));
    };
    render(0);
    moving.x = 20 * px;
    render(20000);
    calls = { hud, &moving, fill };
    render(25000);
    Require(g_observedX[0] == 5 * px - px / 4 && g_stubRenderer.subX == 0,
            "overlay appearing mid-tick leaves world interpolation active and HUD stationary");
    Require(g_observedX[1] == 100 && fill[3] == 100 * px, "fractional pan keeps water fill aligned");
    calls = { &moving, hud, fill };
    render(30000);
    Require(g_observedX[0] == 10 * px - px / 4, "changed scene order keeps interpolation");
    calls = { &moving };
    render(35000);
    Require(g_observedX[0] == 15 * px && g_stubRenderer.subX == 0.25f,
            "world-only pass still uses subpixel upscaling");
    moving.idAndFlags = 43;
    render(36000);
    Require(g_observedX[0] == moving.x, "replacement sprite must not inherit stale motion at the same location");
    Require(moving.x == 20 * px && hud[2] == 80 * px && hud[3] == 50 * px, "scene commands restored");
    std::puts("PASS: SmoothMotion HUD isolation and mid-tick scene changes");
}

void TestRopeMotion() {
    using namespace W2Render;
    ResetMotionInterpolator();
    constexpr int px = 65536;
    int32_t cam[4] = { 0, 0, 0, px };
    int32_t rope[5 + 257 * 3] = { 7, 0xC0000, 0, 7, 9 };
    SpriteCmd worm;
    worm.idAndFlags = 18;
    worm.depth = 0xB0004;
    std::vector<void*> calls = { &worm, rope };
    auto render = [&](int tick, int count, int length) {
        rope[2] = count;
        for (int i = 0; i < count; ++i) {
            rope[5 + 3 * i] = (i == count - 1 ? length : 8 * i) * px;
        }
        worm.x = length * px;
        g_fakeGame.tickMs = 1000 + tick * 20;
        g_testQpc.QuadPart = 1000000 + tick * 20000;
        auto draw = [&]() {
            RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), 2,
                                         reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));
        };
        draw();
        g_testQpc.QuadPart += 10000;
        draw();
        Require(rope[2] == count && rope[5 + 3 * (count - 1)] == length * px && worm.x == length * px,
                "rope and worm restored");
    };
    render(0, 3, 14);
    render(1, 4, 18);
    Require(g_observedX[1] == 0 && g_observedX[3] == 15 * px && g_observedX.back() == g_observedX[0],
            "new segment extends from the previous worm position");
    render(2, 3, 12);
    Require(g_observedX.back() == 15 * px && g_observedX.back() == g_observedX[0],
            "retracting rope stays attached to the worm");
    render(3, 2, 20);
    Require(g_observedX.back() == 20 * px, "a new two-point hook is independent of the attached rope");
    render(4, 256, 2038);
    render(5, 257, 2042);
    Require(g_observedX.back() == 2040 * px, "maximum 256-segment rope");
    std::puts("PASS: SmoothMotion rope extension and retraction");
}

void TestMotionInterpCorrectnessAndPerf() {
    using namespace W2Render;
    GetConfig().smoothMotion = true;
    ResetMotionInterpolator();

    // 1. Correctness across cell boundaries, negative coordinates, animation wrap, and polylines
    int32_t cam[4] = { 100 << 16, 100 << 16, 0, 1 << 16 };
    SpriteCmd sNeg, sBoundary, sWrap;
    sNeg.x = -(10 << 16); sNeg.y = -(20 << 16); sNeg.idAndFlags = 42; sNeg.frameFp = 0x1000;
    sBoundary.x = 47 << 16; sBoundary.y = 47 << 16; sBoundary.idAndFlags = 43; sBoundary.frameFp = 0x1000;
    sWrap.x = 200 << 16; sWrap.y = 200 << 16; sWrap.idAndFlags = 44; sWrap.frameFp = 0xF000;

    LineCmd line;
    line.count = 2;
    line.color = 7;
    line.pts[0] = 300 << 16; line.pts[1] = 300 << 16; line.pts[2] = 0;
    line.pts[3] = 320 << 16; line.pts[4] = 320 << 16; line.pts[5] = 0;

    std::vector<void*> calls = { &sNeg, &sBoundary, &sWrap, &line };

    // Tick 0
    g_fakeGame.tickMs = 1000;
    g_testQpc.QuadPart = 1000000;
    RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), static_cast<int>(calls.size()),
                                 reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));

    // Tick 1 (+20ms): move across negative boundary, across 48px cell boundary, wrap animation, move line
    sNeg.x = 10 << 16; sNeg.y = -(10 << 16);            // +20px X, +10px Y across 0
    sBoundary.x = 67 << 16; sBoundary.y = 57 << 16;     // +20px X, +10px Y across cell 0 -> 1
    sWrap.x = 210 << 16; sWrap.frameFp = 0x0500;        // wrapped frameFp -> must NOT interpolate
    line.pts[0] = 310 << 16; line.pts[1] = 310 << 16;
    line.pts[3] = 330 << 16; line.pts[4] = 330 << 16;

    g_fakeGame.tickMs = 1020;
    g_testQpc.QuadPart = 1020000; // alpha = 0.0
    RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), static_cast<int>(calls.size()),
                                 reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));

    // Mid-tick render (alpha = 0.5)
    g_testQpc.QuadPart = 1030000;
    RenderInterpolatedWorldScene(&calls, nullptr, cam, calls.data(), static_cast<int>(calls.size()),
                                 reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));

    Require(g_observedX.size() == 4, "all 4 commands rendered");
    Require(g_observedX[0] == (0 << 16) && g_observedY[0] == -(15 << 16), "negative coord interp exact");
    Require(g_observedX[1] == (57 << 16) && g_observedY[1] == (52 << 16), "cell boundary interp exact");
    Require(g_observedX[2] == (210 << 16), "animation wrap skips interp");
    Require(g_observedX[3] == (305 << 16) && g_observedY[3] == (305 << 16), "polyline interp exact");
    // Verify verbatim restoration
    Require(sNeg.x == (10 << 16) && sBoundary.x == (67 << 16) && line.pts[0] == (310 << 16),
            "GameScene commands restored verbatim");
    std::puts("PASS: SmoothMotion spatial matching correctness (negatives, boundaries, wrap, polylines)");

    // 2. Worst-case 255-cluster explosion benchmark: 3,000 identical sprites stacked inside 40x40 px
    ResetMotionInterpolator();
    constexpr int kBlastSprites = 3000;
    std::vector<SpriteCmd> blast(kBlastSprites);
    std::vector<void*> blastCalls(kBlastSprites);
    for (int i = 0; i < kBlastSprites; ++i) {
        blast[i].x = (600 + (i % 40)) << 16;
        blast[i].y = (300 + ((i / 40) % 40)) << 16;
        blast[i].z = 100 << 16;
        blast[i].idAndFlags = 77; // identical explosion smoke sprite
        blast[i].frameFp = (i & 0xFF) << 4;
        blastCalls[i] = &blast[i];
    }

    g_fakeGame.tickMs = 2000;
    g_testQpc.QuadPart = 2000000;
    RenderInterpolatedWorldScene(&blastCalls, nullptr, cam, blastCalls.data(), kBlastSprites,
                                 reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));

    LARGE_INTEGER wallFreq = {}, t0 = {}, t1 = {};
    ::QueryPerformanceFrequency(&wallFreq);
    ::QueryPerformanceCounter(&t0);

    // Simulate 10 consecutive 50 Hz ticks with 3,000 dense overlapping sprites
    for (int tick = 1; tick <= 10; ++tick) {
        for (int i = 0; i < kBlastSprites; ++i) {
            blast[i].x += 2 << 16;
            blast[i].y -= 1 << 16;
        }
        g_fakeGame.tickMs = 2000 + static_cast<uint32_t>(tick * 20);
        g_testQpc.QuadPart = 2000000 + tick * 20000;
        RenderInterpolatedWorldScene(&blastCalls, nullptr, cam, blastCalls.data(), kBlastSprites,
                                     reinterpret_cast<NativeSceneRenderFn>(CaptureRenderCallback));
    }

    ::QueryPerformanceCounter(&t1);
    double totalMs = (static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0) / static_cast<double>(wallFreq.QuadPart);
    double perTickMs = totalMs / 10.0;
    std::printf("PASS: 3,000 stacked explosion sprites matched in %.3f ms/tick (10 ticks = %.2f ms)\n",
                perTickMs, totalMs);
    Require(perTickMs < 5.0, "worst-case 3,000-sprite crowded match must be well under 5 ms/tick");
}

int main() {
    TestDirtyRectCoalescing();
    TestMotionCadence();
    TestCameraConfinement();
    TestProjectileTrail();
    TestMotionMatching();
    TestStrideAnchoredWorm();
    TestSceneChanges();
    TestRopeMotion();
    TestMotionInterpCorrectnessAndPerf();
    return 0;
}
