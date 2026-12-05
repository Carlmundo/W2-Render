@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if errorlevel 1 exit /b 1

set "TOOLSET_ARGS="
if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Microsoft\VC\v150\Platforms\Win32\PlatformToolsets\v141_xp" (
    set "TOOLSET_ARGS=-T v141_xp"
) else if not exist "%~dp0third_party\YY-Thunks\YY_Thunks_for_WinXP.obj" (
    echo Error: Neither v141_xp toolset nor YY_Thunks_for_WinXP.obj was found.
    exit /b 1
)

if exist "%~dp0build" rmdir /s /q "%~dp0build"
cmake -S "%~dp0." -B "%~dp0build" -G "Visual Studio 17 2022" -A Win32 %TOOLSET_ARGS%
if errorlevel 1 exit /b 1
cmake --build "%~dp0build" --config Release --clean-first
if errorlevel 1 exit /b 1
echo Build succeeded: %~dp0build\Release\ddraw.dll
