// From a Visual Studio x86 developer prompt:
// cl /nologo /std:c++17 /EHsc /MT /W3 /Fe:build/background_sound_test.exe /Fo:build/background_sound_test.obj tests/background_sound_test.cpp user32.lib
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include "../src/w2_abi.h"
#include <cstdio>
#include <cstdlib>

namespace {
void Require(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

constexpr uint8_t original[] = { 0xC7, 0x44, 0x24, 0x38, 0xE8, 0, 0, 0 };
uint8_t setup[sizeof(original)];
unsigned writes = 0;
}

// Exercise the production code on a copy of the WAV loader's flag assignment.
namespace W2 {
template<class T> T* TestPtrAt(uintptr_t va) {
    Require(va == 0x0043D38C, "only the secondary buffer setup may be read");
    return reinterpret_cast<T*>(setup);
}
bool TestPatchDword(uintptr_t va, uint32_t flags) {
    Require(va == 0x0043D390, "only the secondary buffer flags may change");
    ++writes;
    std::memcpy(setup + 4, &flags, sizeof(flags));
    return true;
}
}

#define PtrAt TestPtrAt
#define PatchDword TestPatchDword
#include "../src/hooks.cpp"
#undef PtrAt
#undef PatchDword

namespace W2Render {
Config& GetConfig() { static Config cfg; return cfg; }
void Log(const char*, ...) {}
// Rendering and frame pacing must never be called during audio setup.
IRenderer& GetRenderer() { std::abort(); }
bool InitializeRenderer(HWND, int, int) { std::abort(); }
void WaitForFrameLimit(bool) { std::abort(); }
void ResetFrameLimiter() { std::abort(); }
void ResetMotionInterpolator() { std::abort(); }
void RenderInterpolatedWorldScene(void*, void*, void*, void* const*, int, NativeSceneRenderFn, bool) {
    std::abort();
}
}

int main() {
    using namespace W2Render;
    Require(GetConfig().backgroundAudio, "background audio defaults to on");
    for (bool render : {false, true}) {
        GetConfig().backgroundRender = render;
        std::memcpy(setup, original, sizeof(setup));
        writes = 0;
        GetConfig().backgroundAudio = false;
        EnableBackgroundSound();
        Require(writes == 0 && std::memcmp(setup, original, sizeof(setup)) == 0,
                "BackgroundAudio=0 keeps native muting on focus loss");

        GetConfig().backgroundAudio = true;
        EnableBackgroundSound();
        DWORD flags;
        std::memcpy(&flags, setup + 4, sizeof(flags));
        Require(writes == 1 && flags == (0xE8 | DSBCAPS_GLOBALFOCUS), "add only global focus");
        EnableBackgroundSound();
        Require(writes == 1, "leave enabled sounds alone");

        for (size_t i = 0; i < sizeof(original); ++i) {
            std::memcpy(setup, original, sizeof(setup));
            setup[i] ^= 1;
            writes = 0;
            EnableBackgroundSound();
            Require(writes == 0, "leave incompatible instructions and flags untouched");
        }
    }
    std::puts("PASS: independent BackgroundAudio and BackgroundRender options, compatible buffers only");
}
