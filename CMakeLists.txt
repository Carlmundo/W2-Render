cmake_minimum_required(VERSION 3.20)
project(W2Render LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "W2-Render must be built as a 32-bit (Win32 / x86) DLL for Worms 2.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(ddraw SHARED
    src/ddraw.def
    src/ddraw_proxy.cpp
    src/config.h
    src/config.cpp
    src/gl_loader.h
    src/gl_loader.cpp
    src/sprite_loader.h
    src/sprite_loader.cpp
    src/renderer.h
    src/renderer.cpp
    src/gl_renderer.h
    src/gl_renderer.cpp
    src/d3d9_renderer.h
    src/d3d9_shaders.h
    src/d3d9_renderer.cpp
    src/motion_interp.h
    src/motion_interp.cpp
    src/hooks.h
    src/hooks.cpp
    src/w2_abi.h
)

target_include_directories(ddraw PRIVATE src)

target_compile_definitions(ddraw PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    WINVER=0x0501
    _WIN32_WINNT=0x0501
)

if(MSVC)
    # /arch:IA32 ensures compatibility with pre-SSE2 Windows XP CPUs (Pentium III / Athlon XP)
    # /Zc:threadSafeInit- avoids Vista+ TLS synchronization on function-local statics
    target_compile_options(ddraw PRIVATE /W3 /MP /EHsc /arch:IA32 /Zc:threadSafeInit-)
    # Static CRT (/MT) so ddraw.dll has zero external MSVC redistributable dependencies
    set_property(TARGET ddraw PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    target_link_options(ddraw PRIVATE
        /SUBSYSTEM:WINDOWS,5.01
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
    )

    if(CMAKE_VS_PLATFORM_TOOLSET MATCHES "_xp$")
        message(STATUS "Building natively for Windows XP with toolset: ${CMAKE_VS_PLATFORM_TOOLSET}")
    else()
        set(YY_THUNKS_XP_OBJ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/YY-Thunks/YY_Thunks_for_WinXP.obj")
        if(EXISTS "${YY_THUNKS_XP_OBJ}")
            message(WARNING "Toolset '${CMAKE_VS_PLATFORM_TOOLSET}' is not an XP toolset; linking YY-Thunks fallback. Prefer -T v141_xp for full Windows XP / pre-SSE2 compatibility.")
            target_link_libraries(ddraw PRIVATE "${YY_THUNKS_XP_OBJ}")
            target_link_options(ddraw PRIVATE
                /ENTRY:DllMainCRTStartupForYY_Thunks
                /alternatename:_YY_ThunksOriginalDllMainCRTStartup@12=__DllMainCRTStartup@12
            )
        else()
            message(FATAL_ERROR "Neither an XP platform toolset (e.g. -T v141_xp) nor YY_Thunks_for_WinXP.obj was found. Aborting build.")
        endif()
    endif()
endif()

target_link_libraries(ddraw PRIVATE
    gdi32
    user32
)

set_target_properties(ddraw PROPERTIES
    OUTPUT_NAME "ddraw"
    PREFIX ""
    SUFFIX ".dll"
)
