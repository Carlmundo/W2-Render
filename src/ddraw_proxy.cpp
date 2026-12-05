#include <windows.h>
#include <unknwn.h>
#include <cstring>
#include "config.h"
#include "hooks.h"
#include "w2_abi.h"

namespace {

HMODULE g_realDDraw = nullptr;
bool g_isWorms2 = false;

void EnsureRealDDraw() {
    if (g_realDDraw) return;
    char sysDir[MAX_PATH] = {};
    GetSystemDirectoryA(sysDir, MAX_PATH);
    std::string path = std::string(sysDir) + "\\ddraw.dll";
    g_realDDraw = LoadLibraryA(path.c_str());
}

const char* g_w2LangName = nullptr;

bool CheckIsWorms2() {
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    const char* name = strrchr(exePath, '\\');
    name = name ? name + 1 : exePath;
    if (_stricmp(name, "worms2.exe") != 0) {
        return false;
    }

    auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleA(nullptr));
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    g_w2LangName = W2::DetectW2LanguageName(nt->FileHeader.TimeDateStamp);
    if (!g_w2LangName) return false;

    // Extra ABI sanity check: verify DD_Display vtable slot 26 (draw_sprite) matches v1.05
    uintptr_t drawSpriteSlot = W2::ResolveVA(W2::VA_DD_DISPLAY_VTABLE) + 26 * 4;
    uint32_t expectedDrawSprite = static_cast<uint32_t>(W2::ExeBase() + 0x0000CA60);
    uint32_t actualDrawSprite = 0;
    std::memcpy(&actualDrawSprite, reinterpret_cast<const void*>(drawSpriteSlot), 4);
    return actualDrawSprite == expectedDrawSprite;
}

void EnableDpiAwareness() {
    // Prevent Windows DPI scaling from blurring our OpenGL framebuffer
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto setDpiCtx = reinterpret_cast<SetDpiCtxFn>(
            GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setDpiCtx) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4
            if (setDpiCtx(reinterpret_cast<HANDLE>(-4))) return;
        }
        using SetDpiAwareFn = BOOL(WINAPI*)();
        auto setDpiAware = reinterpret_cast<SetDpiAwareFn>(
            GetProcAddress(user32, "SetProcessDPIAware"));
        if (setDpiAware) setDpiAware();
    }
}

static void* __stdcall ResolveRealDDrawProc(const char* name) {
    EnsureRealDDraw();
    return g_realDDraw ? reinterpret_cast<void*>(GetProcAddress(g_realDDraw, name)) : nullptr;
}

} // namespace

#define DEFINE_DDRAW_FORWARD(fnName)                                     \
    static const char kDDrawExportName_##fnName[] = #fnName;             \
    extern "C" __declspec(naked) void __cdecl Proxy_##fnName() {         \
        __asm { push offset kDDrawExportName_##fnName }                  \
        __asm { call ResolveRealDDrawProc }                              \
        __asm { test eax, eax }                                          \
        __asm { jz not_found }                                           \
        __asm { jmp eax }                                                \
        __asm { not_found: }                                             \
        __asm { mov eax, 0x80004001 }                                    \
        __asm { ret }                                                    \
    }

DEFINE_DDRAW_FORWARD(AcquireDDThreadLock)
DEFINE_DDRAW_FORWARD(CompleteCreateSysmemSurface)
DEFINE_DDRAW_FORWARD(D3DParseUnknownCommand)
DEFINE_DDRAW_FORWARD(DDGetAttachedSurfaceLcl)
DEFINE_DDRAW_FORWARD(DDInternalLock)
DEFINE_DDRAW_FORWARD(DDInternalUnlock)
DEFINE_DDRAW_FORWARD(DSoundHelp)
DEFINE_DDRAW_FORWARD(DirectDrawCreateClipper)
DEFINE_DDRAW_FORWARD(DllCanUnloadNow)
DEFINE_DDRAW_FORWARD(DllGetClassObject)
DEFINE_DDRAW_FORWARD(GetDDSurfaceLocal)
DEFINE_DDRAW_FORWARD(GetOLEThunkData)
DEFINE_DDRAW_FORWARD(GetSurfaceFromDC)
DEFINE_DDRAW_FORWARD(RegisterSpecialCase)
DEFINE_DDRAW_FORWARD(ReleaseDDThreadLock)

#undef DEFINE_DDRAW_FORWARD

extern "C" {

HRESULT WINAPI Proxy_DirectDrawCreate(GUID* lpGUID, void** lplpDD, IUnknown* pUnkOuter) {
    if (g_isWorms2) {
        W2Render::Log("Forwarding DirectDrawCreate call inside Worms 2 to system ddraw.dll");
    }
    EnsureRealDDraw();
    if (!g_realDDraw) {
        if (lplpDD) *lplpDD = nullptr;
        return E_FAIL;
    }
    using Fn = HRESULT(WINAPI*)(GUID*, void**, IUnknown*);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "DirectDrawCreate"));
    return fn ? fn(lpGUID, lplpDD, pUnkOuter) : E_FAIL;
}

HRESULT WINAPI Proxy_DirectDrawCreateEx(GUID* lpGUID, void** lplpDD, REFIID iid, IUnknown* pUnkOuter) {
    EnsureRealDDraw();
    if (!g_realDDraw) return E_FAIL;
    using Fn = HRESULT(WINAPI*)(GUID*, void**, REFIID, IUnknown*);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "DirectDrawCreateEx"));
    return fn ? fn(lpGUID, lplpDD, iid, pUnkOuter) : E_FAIL;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateA(void* cb, void* ctx) {
    EnsureRealDDraw();
    if (!g_realDDraw) return E_FAIL;
    using Fn = HRESULT(WINAPI*)(void*, void*);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "DirectDrawEnumerateA"));
    return fn ? fn(cb, ctx) : E_FAIL;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateW(void* cb, void* ctx) {
    EnsureRealDDraw();
    if (!g_realDDraw) return E_FAIL;
    using Fn = HRESULT(WINAPI*)(void*, void*);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "DirectDrawEnumerateW"));
    return fn ? fn(cb, ctx) : E_FAIL;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateExA(void* cb, void* ctx, DWORD flags) {
    EnsureRealDDraw();
    if (!g_realDDraw) return E_FAIL;
    using Fn = HRESULT(WINAPI*)(void*, void*, DWORD);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "DirectDrawEnumerateExA"));
    return fn ? fn(cb, ctx, flags) : E_FAIL;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateExW(void* cb, void* ctx, DWORD flags) {
    EnsureRealDDraw();
    if (!g_realDDraw) return E_FAIL;
    using Fn = HRESULT(WINAPI*)(void*, void*, DWORD);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "DirectDrawEnumerateExW"));
    return fn ? fn(cb, ctx, flags) : E_FAIL;
}

HRESULT WINAPI Proxy_SetAppCompatData(DWORD type, DWORD data) {
    EnsureRealDDraw();
    if (!g_realDDraw) return E_NOTIMPL;
    using Fn = HRESULT(WINAPI*)(DWORD, DWORD);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(g_realDDraw, "SetAppCompatData"));
    return fn ? fn(type, data) : E_NOTIMPL;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        g_isWorms2 = CheckIsWorms2();
        if (g_isWorms2) {
            EnableDpiAwareness();
            W2Render::LoadConfig(hinstDLL);
            W2Render::Log("Detected Worms 2 build: %s", g_w2LangName ? g_w2LangName : "Unknown");
            if (!W2Render::InstallHooks()) {
                W2Render::Log("ERROR: Failed to install W2-Render hooks!");
            }
        }
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        if (g_isWorms2) {
            W2Render::ShutdownHooks(lpReserved != nullptr);
            W2Render::CloseLog();
        }
        if (g_realDDraw && !lpReserved) {
            FreeLibrary(g_realDDraw);
            g_realDDraw = nullptr;
        }
    }
    return TRUE;
}
