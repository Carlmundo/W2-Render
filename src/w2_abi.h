#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace W2 {

// Verified PE timestamps for Worms 2 v1.05 across all official language builds
// (All 9 official builds + Polish/wkDLang builds share identical .text and .rdata layouts)
constexpr uint32_t TS_W2_105_EN    = 0x352118A5; // English (also Polish & wkDLang languages)
constexpr uint32_t TS_W2_105_PTBR  = 0x352118BC; // Portuguese (Brazil)
constexpr uint32_t TS_W2_105_ES419 = 0x352118C5; // Spanish (Latin America)
constexpr uint32_t TS_W2_105_DE    = 0x352118CF; // German
constexpr uint32_t TS_W2_105_IT    = 0x352118D7; // Italian
constexpr uint32_t TS_W2_105_ES    = 0x352118E1; // Spanish
constexpr uint32_t TS_W2_105_NL    = 0x352118EC; // Dutch
constexpr uint32_t TS_W2_105_SV    = 0x352118F5; // Swedish
constexpr uint32_t TS_W2_105_FR    = 0x352118FD; // French

inline const char* DetectW2LanguageName(uint32_t peTimestamp) {
    switch (peTimestamp) {
        case TS_W2_105_EN:    return "English";
        case TS_W2_105_PTBR:  return "Portuguese (Brazil)";
        case TS_W2_105_ES419: return "Spanish (Latin America)";
        case TS_W2_105_DE:    return "German";
        case TS_W2_105_IT:    return "Italian";
        case TS_W2_105_ES:    return "Spanish";
        case TS_W2_105_NL:    return "Dutch";
        case TS_W2_105_SV:    return "Swedish";
        case TS_W2_105_FR:    return "French";
        default:              return nullptr;
    }
}

// Worms 2 internal CRT functions (MUST be used with Worms 2's FILE* pointers)
using W2FOpenFn  = void* (__cdecl*)(const char* filename, const char* mode);
using W2FCloseFn = int   (__cdecl*)(void* stream);
using W2FReadFn  = size_t(__cdecl*)(void* dst, size_t size, size_t count, void* stream);
using W2FTellFn  = long  (__cdecl*)(void* stream);
using W2FSeekFn  = int   (__cdecl*)(void* stream, long offset, int origin);

constexpr uintptr_t VA_FOPEN  = 0x0045E620;
constexpr uintptr_t VA_FCLOSE = 0x0045E540;
constexpr uintptr_t VA_FREAD  = 0x0045E640;
constexpr uintptr_t VA_FTELL  = 0x0045E7D0;
constexpr uintptr_t VA_FSEEK  = 0x0045F020;

// Worms 2 allocator & objects
using CreateNewObjFn = void* (__cdecl*)(size_t size);
using DestroyObjFn   = void  (__cdecl*)(void* ptr);
constexpr uintptr_t VA_CREATE_NEW_OBJ = 0x00451950;
constexpr uintptr_t VA_DESTROY_OBJ    = 0x00451980;

// ColourPalette (size 0xA14)
// Verified from 0x45A070 .. 0x45A280:
//   +0x000: int32_t startIndex
//   +0x004: int32_t endIndex
//   +0x008: int16_t rgb[256][3]   (6 bytes per entry: R, G, B as int16_t; 256*6 = 1536 = 0x600 bytes -> ends at 0x608)
//   +0x608: int16_t freeCount
//   +0x60A: int16_t freeStack[256] (512 = 0x200 bytes -> ends at 0x80A)
//   +0x80A: int16_t usedCount
//   +0x80C: int16_t usedList[256]  (512 = 0x200 bytes -> ends at 0xA0C)
//   +0xA0C: int32_t dirty
//   +0xA10: int32_t iterCursor
#pragma pack(push, 1)
struct ColourPalette {
    int32_t startIndex;
    int32_t endIndex;
    int16_t rgb[256][3];
    int16_t freeCount;
    int16_t freeStack[256];
    int16_t usedCount;
    int16_t usedList[256];
    int32_t dirty;
    int32_t iterCursor;
};
#pragma pack(pop)
static_assert(sizeof(ColourPalette) == 0xA14, "ColourPalette ABI mismatch");

using ColourPaletteCtorFn     = ColourPalette* (__thiscall*)(ColourPalette*, int, int);
using ColourPaletteInsertFn   = int (__thiscall*)(ColourPalette*, uint16_t*);
using ColourPaletteGetRangeFn = void (__thiscall*)(ColourPalette*, int*, int*);

constexpr uintptr_t VA_COLOURPALETTE_CTOR   = 0x0045A070;
constexpr uintptr_t VA_COLOURPALETTE_INSERT = 0x0045A0E0;

// BitmapImage (size 0x2C)
struct BitmapImage {
    void*    vtable;
    int32_t  ownsBuffer;
    uint8_t* pixels;
    int32_t  bitDepth;
    int32_t  strideBytes;
    int32_t  width;
    int32_t  height;
    int32_t  clipX0;
    int32_t  clipY0;
    int32_t  clipX1;
    int32_t  clipY1;
};
static_assert(sizeof(BitmapImage) == 0x2C, "BitmapImage ABI mismatch");

// Key Worms 2 function & data addresses (VA = base + rva, image base = 0x400000)
constexpr uintptr_t VA_DD_DISPLAY_VTABLE   = 0x0046B2A8;
constexpr uintptr_t VA_DD_DISPLAY_CTOR     = 0x0040B280;
constexpr uintptr_t VA_DD_DISPLAY_DESTROY  = 0x0040B680;
constexpr uintptr_t VA_DD_DISPLAY_ISLOST   = 0x0040E280;
constexpr uintptr_t VA_DD_DISPLAY_RESTORE  = 0x0040E2B0;

// DD_Display font helpers (kept intact, zero DirectDraw calls)
constexpr uintptr_t VA_DD_FONT_LOAD_FILE   = 0x0040C270;
constexpr uintptr_t VA_DD_FONT_CREATE      = 0x0040C130;
constexpr uintptr_t VA_DD_FONT_RENDER      = 0x0040C3B0;
constexpr uintptr_t VA_DD_FONT_CHAR_H      = 0x0040C460;
constexpr uintptr_t VA_DD_FONT_ENQUIRE     = 0x0040C410;
constexpr uintptr_t VA_DD_FONT_DESTROY     = 0x0040C490;

// Other hooked / referenced functions
constexpr uintptr_t VA_CREATE_WND          = 0x0042BA00;
constexpr uintptr_t VA_WNDPROC_WRAPPER     = 0x0042B9A0;
constexpr uintptr_t VA_WNDPROC             = 0x0042B6A0;
constexpr uintptr_t VA_INIT_GAME_DD_CALL   = 0x00433E9E;
constexpr uintptr_t VA_GAME_TICK           = 0x00434730; // int __cdecl(), 5 = quit
constexpr uintptr_t VA_RENDER_GAME         = 0x00434750;
constexpr uintptr_t VA_DD_GAME_RENDER      = 0x00434830;
constexpr uintptr_t VA_DD_GAME_RENDER_CALL = 0x004348B1;
constexpr uintptr_t VA_DD_MOUSE_READ       = 0x004342C0;
constexpr uintptr_t VA_SOUND_LOAD_SET_FLAGS = 0x0043D38C; // DD_Sound::sound_load, DSBUFFERDESC::dwFlags
constexpr uintptr_t VA_LOAD_BITMAP         = 0x0043E2A0;
constexpr uintptr_t VA_LOAD_LANDSCAPE_FG_CALL = 0x004599F5;
constexpr uintptr_t VA_BITMAP_CTOR         = 0x0043E650;
constexpr uintptr_t VA_BITMAP_SIZE         = 0x0043E8D0;
constexpr uintptr_t VA_CHAT_LOG_WRITE      = 0x00405340;
constexpr uintptr_t VA_GAME_CHAT_BMP_CALL  = 0x004412D7;
constexpr uintptr_t VA_GAME_CHAT_EDIT_CALL = 0x00441343;
constexpr uintptr_t VA_GAME_ADD_CHAT_LINE  = 0x00443330;
constexpr uintptr_t VA_GAME_DRAW_PLAYERS   = 0x004460C0;
constexpr uintptr_t VA_GAME_RENDER_CHAT    = 0x00446360;
constexpr uintptr_t VA_GAME_APPLY_FADE     = 0x004464E0;
constexpr uintptr_t VA_GAME_RENDER         = 0x00446630;
constexpr uintptr_t VA_EDITBOX_CTOR        = 0x0045D650;
constexpr uintptr_t VA_EDITBOX_IS_DIRTY    = 0x0045D8C0;
constexpr uintptr_t VA_EDITBOX_RENDER      = 0x0045D930;
constexpr uintptr_t VA_GAMESCENE_RENDER    = 0x0040F330;
constexpr uintptr_t VA_GAMESCENE_COMPARE   = 0x00410100;
constexpr uintptr_t VA_WATER_RISE_HOOK     = 0x004285FE;
constexpr uintptr_t VA_CHAT_LINE_BUF       = 0x004928A0;

// Globals in worms2.exe
constexpr uintptr_t VA_GLOBAL_HWND         = 0x0048BCE8;
constexpr uintptr_t VA_GLOBAL_HINST        = 0x0048BCEC;
constexpr uintptr_t VA_GLOBAL_PDD_DISPLAY  = 0x004799B4;
constexpr uintptr_t VA_GLOBAL_W2DS         = 0x004799C4;
constexpr uintptr_t VA_GLOBAL_GAME_PTR     = 0x004799AC;
constexpr uintptr_t VA_GLOBAL_SUSPENDED    = 0x00479460;
constexpr uintptr_t VA_GLOBAL_QUIT_FLAG    = 0x00479470;
constexpr uintptr_t VA_GLOBAL_CURSOR_X     = 0x00479478;
constexpr uintptr_t VA_GLOBAL_CURSOR_Y     = 0x0047947C;
constexpr uintptr_t VA_GLOBAL_WND_READY    = 0x00479480;
constexpr uintptr_t VA_GLOBAL_IS_MINIMIZED = 0x00479484;
constexpr uintptr_t VA_GLOBAL_IS_ACTIVE    = 0x00479488;
constexpr uintptr_t VA_GLOBAL_MOUSE_DX     = 0x0047948C;
constexpr uintptr_t VA_GLOBAL_MOUSE_DY     = 0x00479490;
constexpr uintptr_t VA_GLOBAL_MOUSE_BTNS   = 0x00479494;

// Game::render passes these GameGlobal fields to GameSceneCamera::confine.
constexpr size_t OFF_GAME_GLOBAL       = 0x5C9C;
constexpr size_t OFF_VIEWPORT_WIDTH    = 0x3114;
constexpr size_t OFF_VIEWPORT_HEIGHT   = 0x3118;
constexpr size_t OFF_MIN_X_FP          = 0x9DC0;
constexpr size_t OFF_MAX_X_FP          = 0x9DC4;
constexpr size_t OFF_MIN_Y_FP          = 0x9DC8;
constexpr size_t OFF_MAX_Y_FP          = 0x9DCC;

// DD_Display field offsets
constexpr size_t OFF_DD_WIDTH       = 0x0008;
constexpr size_t OFF_DD_HEIGHT      = 0x000C;
constexpr size_t OFF_DD_CLIP_X0     = 0x0010;
constexpr size_t OFF_DD_CLIP_Y0     = 0x0014;
constexpr size_t OFF_DD_CLIP_X1     = 0x0018;
constexpr size_t OFF_DD_CLIP_Y1     = 0x001C;
constexpr size_t OFF_DD_FOCUS_X     = 0x0020;
constexpr size_t OFF_DD_FOCUS_Y     = 0x0024;
constexpr size_t OFF_DD_HWND        = 0x002C;
constexpr size_t OFF_DD_FONTS       = 0x4950; // 32 pointers
constexpr size_t OFF_DD_FONT_BANK   = 0x48D0; // 32 ints (4224 + 0x3850)
constexpr size_t OFF_DD_FONT_PAL    = 0x4850; // 32 ints (4096 + 0x3850)
constexpr size_t OFF_DD_PALETTES    = 0x49D0; // 8 ColourPalette*
constexpr size_t OFF_DD_PAL_REFCNT  = 0x49F0; // 8 refcounts

// Resolution immediate patch addresses (from W2-RE & verified in worms2.exe)
constexpr uintptr_t VA_PATCH_WATER_CRIT_ZONE = 0x004285E7;
constexpr uintptr_t VA_PATCH_CAVERN_EAT_LIM  = 0x004285F4;
constexpr uintptr_t VA_PATCH_INIT_HEIGHT     = 0x00433E8A;
constexpr uintptr_t VA_PATCH_INIT_WIDTH      = 0x00433E92;
constexpr uintptr_t VA_PATCH_AL_SWUNK1       = 0x0044669A;
constexpr uintptr_t VA_PATCH_AL_WUNK2        = 0x004466B1;
constexpr uintptr_t VA_PATCH_AL_HSIDES       = 0x004466D7;
constexpr uintptr_t VA_PATCH_AL_TOPINFIDEL   = 0x004466DC;
constexpr uintptr_t VA_PATCH_AL_LEFTOFF      = 0x00446705;
constexpr uintptr_t VA_PATCH_AL_RENDER_TOP   = 0x00446716;
constexpr uintptr_t VA_PATCH_AL_RENDER_LEFT  = 0x0044671B;
constexpr uintptr_t VA_PATCH_TOP_OFFSET      = 0x00446736;
constexpr uintptr_t VA_PATCH_HSIDES          = 0x00446740;
constexpr uintptr_t VA_PATCH_LEFT_OFFSET     = 0x0044674B;
constexpr uintptr_t VA_PATCH_VSIDES          = 0x00446755;
constexpr uintptr_t VA_PATCH_RENDER_TOP      = 0x00446771;
constexpr uintptr_t VA_PATCH_RENDER_LEFT     = 0x00446776;

inline uintptr_t ExeBase() {
    return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
}

inline uintptr_t ResolveVA(uintptr_t va) {
    return ExeBase() + (va - 0x00400000);
}

template <typename T>
inline T* PtrAt(uintptr_t va) {
    return reinterpret_cast<T*>(ResolveVA(va));
}

template <typename T>
inline T& Field(void* obj, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(obj) + offset);
}

inline bool WriteMemory(void* dst, const void* src, size_t size) {
    DWORD oldProt = 0;
    if (!VirtualProtect(dst, size, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    std::memcpy(dst, src, size);
    FlushInstructionCache(GetCurrentProcess(), dst, size);
    DWORD unused = 0;
    VirtualProtect(dst, size, oldProt, &unused);
    return true;
}

inline bool PatchDword(uintptr_t va, uint32_t value) {
    return WriteMemory(reinterpret_cast<void*>(ResolveVA(va)), &value, sizeof(value));
}

inline bool WriteJump(uintptr_t va, const void* target, size_t patchLen = 5, bool isCall = false) {
    if (patchLen < 5) return false;
    uint8_t buf[32];
    if (patchLen > sizeof(buf)) return false;
    uintptr_t src = ResolveVA(va);
    buf[0] = isCall ? 0xE8 : 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (src + 5));
    std::memcpy(buf + 1, &rel, 4);
    for (size_t i = 5; i < patchLen; ++i) buf[i] = 0x90;
    return WriteMemory(reinterpret_cast<void*>(src), buf, patchLen);
}

} // namespace W2
