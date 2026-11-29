#include "config.h"
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <algorithm>

namespace W2Render {

static Config g_config;
static FILE* g_logFile = nullptr;
static CRITICAL_SECTION g_logCs;
static bool g_logCsInit = false;

Config& GetConfig() {
    return g_config;
}

static std::string GetModuleDirectory(HMODULE hModule) {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(hModule, path, MAX_PATH);
    std::string s(path);
    size_t pos = s.find_last_of("\\/");
    if (pos != std::string::npos) {
        s.resize(pos + 1);
    }
    return s;
}

static bool FileExists(const std::string& path) {
    DWORD attr = GetFileAttributesA(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static void WriteDefaultIni(const std::string& iniPath) {
    FILE* f = fopen(iniPath.c_str(), "wb");
    if (!f) return;
    static const char* kDefaultIni =
        "[Display]\r\n"
        "; Renderer - auto, opengl, or direct3d9\r\n"
        "Renderer = auto\r\n\r\n"
        "; Display mode - windowed, borderless, or fullscreen\r\n"
        "DisplayMode = borderless\r\n\r\n"
        "; Open map resolution (0 = desktop resolution)\r\n"
        "OpenWidth = 0\r\n"
        "OpenHeight = 0\r\n\r\n"
        "; Cavern map resolution (0 = clamped value of OpenWidth/OpenHeight)\r\n"
        "CavernWidth = 0\r\n"
        "CavernHeight = 0\r\n\r\n"
        "; Window size in windowed mode (0 = match OpenWidth/OpenHeight)\r\n"
        "WindowWidth = 0\r\n"
        "WindowHeight = 0\r\n\r\n"
        "; Center window on screen when in windowed mode\r\n"
        "CenterWindow = 1\r\n\r\n"
        "; VSync\r\n"
        "VSync = 1\r\n\r\n"
        "; Frame rate limit (0 = unlimited)\r\n"
        "LimitFPS = 0\r\n\r\n"
        "; Allow Alt+Enter to toggle between windowed and borderless fullscreen\r\n"
        "AltEnter = 1\r\n\r\n"
        "[Quality]\r\n"
        "; Texture filter - nearest or bicubic (original or smooth)\r\n"
        "TextureFilter = bicubic\r\n\r\n"
        "; Smooth sky gradient - 0 = classic/dithered sky, 1 = smooth 24-bit sky gradient\r\n"
        "SmoothSkyGradient = 1\r\n\r\n"
        "; Motion interpolation - 0 = original 50 Hz, 1 = smooth high-FPS interpolation (online safe)\r\n"
        "MotionInterpolation = 1\r\n\r\n"
        "[Zooming]\r\n"
        "; Enable in-game zooming\r\n"
        "Enable = 1\r\n\r\n"
        "; Split zoom - 1 = zooming world keeps UI at its own scale (hold Ctrl to zoom UI)\r\n"
        "SplitZoom = 1\r\n\r\n"
        "; Zoom with mouse wheel (middle-click to reset)\r\n"
        "UseMouseWheel = 1\r\n\r\n"
        "; Zoom with keyboard keys (configured via rebind.exe / Keys.ini)\r\n"
        "UseKeyboardZoom = 1\r\n\r\n"
        "; Zoom with touchscreen/trackpad pinch\r\n"
        "UseTouchscreenZoom = 1\r\n\r\n"
        "[Input]\r\n"
        "; Mouse sensitivity multiplier (1.0 = default)\r\n"
        "MouseSensitivity = 1.0\r\n\r\n"
        "; Allow Ctrl+G to release/recapture cursor in windowed mode\r\n"
        "UnlockCursor = 1\r\n\r\n"
        "[Debug]\r\n"
        "; Logging to W2Render.log\r\n"
        "EnableLog = 1\r\n\r\n"
        "; OpenGL version select - auto (3.3 -> 2.0 -> 1.1), 3.3, 2.0, or 1.1\r\n"
        "OpenGLBackend = auto\r\n";
    fwrite(kDefaultIni, 1, strlen(kDefaultIni), f);
    fclose(f);
}

static std::string ToLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

static UINT ParseVirtualKey(const char* section, const char* key, UINT fallback, const char* ini) {
    char buf[64] = {};
    GetPrivateProfileStringA(section, key, "", buf, sizeof(buf), ini);
    if (buf[0] == '\0') return fallback;
    char* end = nullptr;
    unsigned long val = strtoul(buf, &end, 0);
    if (end == buf || val == 0 || val > 0xFF) return fallback;
    return static_cast<UINT>(val);
}

void LoadConfig(HMODULE hModule) {
    if (!g_logCsInit) {
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
    }

    std::string dir = GetModuleDirectory(hModule);
    g_config.iniPath = dir + "render.ini";
    g_config.keysIniPath = dir + "Keys.ini";
    g_config.logPath = dir + "W2Render.log";

    if (!FileExists(g_config.iniPath)) {
        WriteDefaultIni(g_config.iniPath);
    }

    const char* ini = g_config.iniPath.c_str();

    char buf[128] = {};
    GetPrivateProfileStringA("Display", "Renderer", "auto", buf, sizeof(buf), ini);
    std::string apiStr = ToLower(buf);
    if (apiStr == "direct3d9") {
        g_config.rendererApi = RendererAPI::Direct3D9;
    } else if (apiStr == "opengl") {
        g_config.rendererApi = RendererAPI::OpenGL;
    } else {
        g_config.rendererApi = RendererAPI::Auto;
    }

    GetPrivateProfileStringA("Display", "DisplayMode", "borderless", buf, sizeof(buf), ini);
    std::string mode = ToLower(buf);
    if (mode == "windowed" || mode == "window") {
        g_config.displayMode = DisplayMode::Windowed;
    } else if (mode == "fullscreen" || mode == "exclusive") {
        g_config.displayMode = DisplayMode::Fullscreen;
    } else {
        g_config.displayMode = DisplayMode::Borderless;
    }

    g_config.width = GetPrivateProfileIntA("Display", "OpenWidth", 0, ini);
    g_config.height = GetPrivateProfileIntA("Display", "OpenHeight", 0, ini);
    g_config.cavernWidth = GetPrivateProfileIntA("Display", "CavernWidth", 0, ini);
    g_config.cavernHeight = GetPrivateProfileIntA("Display", "CavernHeight", 0, ini);
    g_config.windowWidth = GetPrivateProfileIntA("Display", "WindowWidth", 0, ini);
    g_config.windowHeight = GetPrivateProfileIntA("Display", "WindowHeight", 0, ini);
    g_config.centerWindow = GetPrivateProfileIntA("Display", "CenterWindow", 1, ini) != 0;
    g_config.vsync = GetPrivateProfileIntA("Display", "VSync", 1, ini) != 0;
    g_config.limitFps = GetPrivateProfileIntA("Display", "LimitFPS", 0, ini);
    if (g_config.limitFps < 0) g_config.limitFps = 0;
    g_config.altEnterToggle = GetPrivateProfileIntA("Display", "AltEnter", 1, ini) != 0;

    GetPrivateProfileStringA("Quality", "TextureFilter", "bicubic", buf, sizeof(buf), ini);
    std::string filt = ToLower(buf);
    if (filt == "nearest" || filt == "point" || filt == "pixel") {
        g_config.textureFilter = TextureFilter::Nearest;
    } else {
        g_config.textureFilter = TextureFilter::Bicubic;
    }

    g_config.smoothSkyGradient = GetPrivateProfileIntA("Quality", "SmoothSkyGradient", 1, ini) != 0;
    g_config.motionInterpolation = GetPrivateProfileIntA("Quality", "MotionInterpolation", 1, ini) != 0;

    g_config.enableZoom = GetPrivateProfileIntA("Zooming", "Enable", 1, ini) != 0;
    g_config.separateUI = GetPrivateProfileIntA("Zooming", "SplitZoom", 1, ini) != 0;
    g_config.useMouseWheel = GetPrivateProfileIntA("Zooming", "UseMouseWheel", 1, ini) != 0;
    g_config.useKeyboardZoom = GetPrivateProfileIntA("Zooming", "UseKeyboardZoom", 1, ini) != 0;
    g_config.useTouchscreenZoom = GetPrivateProfileIntA("Zooming", "UseTouchscreenZoom", 1, ini) != 0;

    // Read zoom keybindings from Keys.ini (same behavior & defaults as wkReSolution)
    const char* keysIni = g_config.keysIniPath.c_str();
    g_config.keyZoomIn      = ParseVirtualKey("Keys", "ZoomIn",      VK_ADD,      keysIni);
    g_config.keyZoomOut     = ParseVirtualKey("Keys", "ZoomOut",     VK_SUBTRACT, keysIni);
    g_config.keyNumpadPlus  = ParseVirtualKey("Keys", "NumpadPlus",  VK_ADD,      keysIni);
    g_config.keyNumpadMinus = ParseVirtualKey("Keys", "NumpadMinus", VK_SUBTRACT, keysIni);
    g_config.keyZoomReset   = ParseVirtualKey("Keys", "ZoomReset",   VK_END,      keysIni);

    GetPrivateProfileStringA("Input", "MouseSensitivity", "1.0", buf, sizeof(buf), ini);
    g_config.mouseSensitivity = static_cast<float>(atof(buf));
    if (g_config.mouseSensitivity <= 0.05f || g_config.mouseSensitivity > 10.0f) {
        g_config.mouseSensitivity = 1.0f;
    }
    g_config.allowCursorRelease = GetPrivateProfileIntA("Input", "UnlockCursor", 1, ini) != 0;
    g_config.enableLog = GetPrivateProfileIntA("Debug", "EnableLog", 1, ini) != 0;

    GetPrivateProfileStringA("Debug", "OpenGLBackend", "auto", buf, sizeof(buf), ini);
    std::string backendStr = ToLower(buf);
    if (backendStr == "3.3" || backendStr == "gl33" || backendStr == "33") {
        g_config.preferredBackend = GLBackendPref::GL33;
    } else if (backendStr == "2.0" || backendStr == "2.1" || backendStr == "gl20" || backendStr == "20") {
        g_config.preferredBackend = GLBackendPref::GL20;
    } else if (backendStr == "1.1" || backendStr == "gl11" || backendStr == "11") {
        g_config.preferredBackend = GLBackendPref::GL11;
    } else {
        g_config.preferredBackend = GLBackendPref::Auto;
    }

    if (g_config.enableLog && !g_logFile) {
        g_logFile = fopen(g_config.logPath.c_str(), "wb");
    }

    Log("W2-Render initialized. INI: %s", g_config.iniPath.c_str());
    Log("Renderer=%s DisplayMode=%s OpenWidth=%d OpenHeight=%d Cavern=%dx%d Window=%dx%d VSync=%d LimitFPS=%d Filter=%s Interp=%d Zoom=%d SplitZoom=%d",
        apiStr.c_str(), mode.c_str(), g_config.width, g_config.height,
        g_config.cavernWidth, g_config.cavernHeight,
        g_config.windowWidth, g_config.windowHeight,
        g_config.vsync ? 1 : 0, g_config.limitFps, filt.c_str(),
        g_config.motionInterpolation ? 1 : 0,
        g_config.enableZoom ? 1 : 0, g_config.separateUI ? 1 : 0);
    Log("Zoom keys (Keys.ini=%s): ZoomIn=0x%02X ZoomOut=0x%02X ZoomReset=0x%02X NumpadPlus=0x%02X NumpadMinus=0x%02X",
        FileExists(g_config.keysIniPath) ? "found" : "defaults",
        g_config.keyZoomIn, g_config.keyZoomOut, g_config.keyZoomReset,
        g_config.keyNumpadPlus, g_config.keyNumpadMinus);
}

void Log(const char* fmt, ...) {
    if (!g_config.enableLog || !g_logFile) return;
    EnterCriticalSection(&g_logCs);
    DWORD ms = GetTickCount();
    fprintf(g_logFile, "[%08lu] ", static_cast<unsigned long>(ms));
    va_list args;
    va_start(args, fmt);
    vfprintf(g_logFile, fmt, args);
    va_end(args);
    fputc('\n', g_logFile);
    fflush(g_logFile);
    LeaveCriticalSection(&g_logCs);
}

void CloseLog() {
    if (!g_logCsInit) return;
    EnterCriticalSection(&g_logCs);
    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    LeaveCriticalSection(&g_logCs);
}

} // namespace W2Render
