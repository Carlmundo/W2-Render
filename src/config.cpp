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
        "; Renderer - auto, direct3d9, or opengl\r\n"
        "Renderer = auto\r\n\r\n"
        "; Display mode - windowed, borderless, or fullscreen\r\n"
        "DisplayMode = borderless\r\n\r\n"
        "; Open map resolution (0 = desktop resolution)\r\n"
        "OpenWidth = 0\r\n"
        "OpenHeight = 0\r\n\r\n"
        "; Cavern map resolution (0 = clamped value of OpenWidth/OpenHeight)\r\n"
        "CavernWidth = 0\r\n"
        "CavernHeight = 0\r\n\r\n"
        "; VSync\r\n"
        "VSync = 1\r\n\r\n"
        "; Frame rate limit (0 = unlimited)\r\n"
        "LimitFPS = 0\r\n\r\n"
        "; Draw the game when it is not focused\r\n"
        "BackgroundRender = 1\r\n\r\n"
        "; Play audio when the game is not focused\r\n"
        "BackgroundAudio = 1\r\n\r\n"
        "[Enhance]\r\n"
        "; Texture filter - nearest or bicubic (original or smooth)\r\n"
        "TextureFilter = bicubic\r\n\r\n"
        "; Smooth sky gradient - 0 = classic/dithered sky, 1 = smooth 24-bit sky gradient\r\n"
        "SmoothSkyGradient = 1\r\n\r\n"
        "; Motion interpolation - 0 = original 50 Hz, 1 = smooth high-FPS movement\r\n"
        "SmoothMotion = 1\r\n\r\n"
        "; Chat font size - default (original), small, medium, or large\r\n"
        "ChatFont = medium\r\n\r\n"
        "[Zoom]\r\n"
        "; Enable in-game zooming (hold Ctrl to zoom UI)\r\n"
        "Enable = 1\r\n\r\n"
        "; Zoom with mouse wheel (middle-click to reset)\r\n"
        "MouseWheel = 1\r\n\r\n"
        "; Zoom with keyboard keys (configured via rebind.exe / Keys.ini)\r\n"
        "Keyboard = 1\r\n\r\n"
        "; Zoom with touchscreen/trackpad pinch\r\n"
        "Touchscreen = 1\r\n\r\n"
        "[Input]\r\n"
        "; Mouse sensitivity multiplier (1.0 = default)\r\n"
        "MouseSensitivity = 1.0\r\n\r\n"
        "; Allow Ctrl+G to release/recapture cursor in windowed mode\r\n"
        "UnlockCursor = 1\r\n\r\n"
        "; Allow Alt+Enter to toggle between windowed and borderless fullscreen\r\n"
        "AltEnter = 1\r\n\r\n"
        "[Debug]\r\n"
        "; Logging to render.log\r\n"
        "Log = 0\r\n\r\n"
        "; OpenGL version select - auto (3.3 -> 2.0 -> 1.1), 3.3, 2.0, or 1.1\r\n"
        "OpenGLVersion = auto\r\n";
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
    g_config.logPath = dir + "render.log";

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
    g_config.vsync = GetPrivateProfileIntA("Display", "VSync", 1, ini) != 0;
    g_config.limitFps = GetPrivateProfileIntA("Display", "LimitFPS", 0, ini);
    if (g_config.limitFps < 0) g_config.limitFps = 0;
    g_config.backgroundRender = GetPrivateProfileIntA("Display", "BackgroundRender", 1, ini) != 0;
    g_config.backgroundAudio = GetPrivateProfileIntA("Display", "BackgroundAudio", 1, ini) != 0;

    GetPrivateProfileStringA("Enhance", "TextureFilter", "bicubic", buf, sizeof(buf), ini);
    std::string filt = ToLower(buf);
    if (filt == "nearest" || filt == "point" || filt == "pixel") {
        g_config.textureFilter = TextureFilter::Nearest;
    } else {
        g_config.textureFilter = TextureFilter::Bicubic;
    }

    g_config.smoothSkyGradient = GetPrivateProfileIntA("Enhance", "SmoothSkyGradient", 1, ini) != 0;
    g_config.smoothMotion = GetPrivateProfileIntA("Enhance", "SmoothMotion", 1, ini) != 0;

    GetPrivateProfileStringA("Enhance", "ChatFont", "medium", buf, sizeof(buf), ini);
    std::string chatFontStr = ToLower(buf);
    if (chatFontStr == "default") {
        g_config.chatFont = ChatFont::Default;
    } else if (chatFontStr == "small") {
        g_config.chatFont = ChatFont::Small;
    } else if (chatFontStr == "large") {
        g_config.chatFont = ChatFont::Large;
    } else {
        g_config.chatFont = ChatFont::Medium;
        chatFontStr = "medium";
    }

    g_config.enableZoom = GetPrivateProfileIntA("Zoom", "Enable", 1, ini) != 0;
    g_config.useMouseWheel = GetPrivateProfileIntA("Zoom", "MouseWheel", 1, ini) != 0;
    g_config.useKeyboardZoom = GetPrivateProfileIntA("Zoom", "Keyboard", 1, ini) != 0;
    g_config.useTouchscreenZoom = GetPrivateProfileIntA("Zoom", "Touchscreen", 1, ini) != 0;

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
    g_config.altEnterToggle = GetPrivateProfileIntA("Input", "AltEnter", 1, ini) != 0;
    g_config.enableLog = GetPrivateProfileIntA("Debug", "Log", 0, ini) != 0;

    GetPrivateProfileStringA("Debug", "OpenGLVersion", "auto", buf, sizeof(buf), ini);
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
    Log("Renderer=%s DisplayMode=%s OpenWidth=%d OpenHeight=%d Cavern=%dx%d VSync=%d LimitFPS=%d "
        "BackgroundRender=%d BackgroundAudio=%d Filter=%s Sky=%d SmoothMotion=%d Zoom=%d ChatFont=%s",
        apiStr.c_str(), mode.c_str(), g_config.width, g_config.height,
        g_config.cavernWidth, g_config.cavernHeight,
        g_config.vsync ? 1 : 0, g_config.limitFps,
        g_config.backgroundRender ? 1 : 0, g_config.backgroundAudio ? 1 : 0, filt.c_str(),
        g_config.smoothSkyGradient ? 1 : 0,
        g_config.smoothMotion ? 1 : 0,
        g_config.enableZoom ? 1 : 0,
        chatFontStr.c_str());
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
