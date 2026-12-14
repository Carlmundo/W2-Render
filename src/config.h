#pragma once
#include <windows.h>
#include <string>

namespace W2Render {

enum class DisplayMode {
    Windowed,
    Borderless,
    Fullscreen
};

enum class TextureFilter {
    Nearest,
    Bicubic
};

enum class RendererAPI {
    Auto,
    OpenGL,
    Direct3D9
};

enum class GLBackendPref {
    Auto,
    GL33,
    GL20,
    GL11
};

enum class ChatFont {
    Default, // No changes (native Worms 2 chat: smlwht2 / 12px)
    Small,   // data\fnt\smlwht1.fnt (ID 7,  12px) + sml*1 color fonts
    Medium,  // data\fnt\stdwht1.fnt (ID 15, 16px) + std*1 color fonts
    Large    // data\fnt\medwht1.fnt (ID 23, 24px) + med*1 color fonts
};

struct Config {
    RendererAPI rendererApi = RendererAPI::Auto;
    DisplayMode displayMode = DisplayMode::Borderless;
    int width = 0;          // 0 = auto desktop width
    int height = 0;         // 0 = auto desktop height
    int cavernWidth = 0;    // 0 = use width (safely clamped)
    int cavernHeight = 0;   // 0 = use height (safely clamped)
    bool vsync = true;
    int limitFps = 0;       // 0 = unlimited
    bool backgroundRender = true;
    bool backgroundAudio = true;

    // Enhance ([Enhance] in render.ini)
    TextureFilter textureFilter = TextureFilter::Bicubic;
    bool smoothSkyGradient = true;
    bool smoothMotion = true;
    ChatFont chatFont = ChatFont::Medium;

    // Zoom ([Zoom] in render.ini + [Keys] in Keys.ini)
    bool enableZoom = true;
    bool useMouseWheel = true;
    bool useKeyboardZoom = true;
    bool useTouchscreenZoom = true;
    UINT keyZoomIn = VK_ADD;             // Keys.ini [Keys] ZoomIn (default VK_ADD)
    UINT keyZoomOut = VK_SUBTRACT;       // Keys.ini [Keys] ZoomOut (default VK_SUBTRACT)
    UINT keyNumpadPlus = VK_ADD;         // Keys.ini [Keys] NumpadPlus (default VK_ADD)
    UINT keyNumpadMinus = VK_SUBTRACT;   // Keys.ini [Keys] NumpadMinus (default VK_SUBTRACT)
    UINT keyZoomReset = VK_END;          // Keys.ini [Keys] ZoomReset (default VK_END)

    // Input ([Input] in render.ini)
    float mouseSensitivity = 1.0f;
    bool allowCursorRelease = true;
    bool altEnterToggle = true;

    bool enableLog = false;
    GLBackendPref preferredBackend = GLBackendPref::Auto;

    std::string iniPath;
    std::string keysIniPath;
    std::string logPath;
};

Config& GetConfig();
void LoadConfig(HMODULE hModule);
void Log(const char* fmt, ...);
void CloseLog();

} // namespace W2Render
