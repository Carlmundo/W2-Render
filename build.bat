@echo off
setlocal
if not exist "%~dp0third_party\YY-Thunks\YY_Thunks_for_WinXP.obj" (
    echo Error: YY_Thunks_for_WinXP.obj not found at "%~dp0third_party\YY-Thunks\YY_Thunks_for_WinXP.obj"
    exit /b 1
)
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if errorlevel 1 exit /b 1
cmake -S "%~dp0." -B "%~dp0build" -G "Visual Studio 17 2022" -A Win32
if errorlevel 1 exit /b 1
cmake --build "%~dp0build" --config Release --clean-first
if errorlevel 1 exit /b 1
echo Build succeeded: %~dp0build\Release\ddraw.dll
