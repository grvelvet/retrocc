@echo off
setlocal enabledelayedexpansion

if "%~1"=="" goto :usage
if /i "%~1"=="-h" goto :usage
if /i "%~1"=="--help" goto :usage
if /i "%~1"=="/?" goto :usage

set "PRESET=%~1"
set "GAME=%~2"
set "RENDER=%~3"
if "%GAME%"=="" set "GAME=_template"
if "%RENDER%"=="" set "RENDER=auto"

if /i "%PRESET%"=="x64" (
    set "OUT_DIR=build_x64"
    set "NEED_NINJA=1"
    set "NEED_CXX=x86_64-w64-mingw32-clang++"
) else if /i "%PRESET%"=="x86" (
    set "OUT_DIR=build_x86"
    set "NEED_NINJA=1"
    set "NEED_CXX=i686-w64-mingw32-clang++"
) else if /i "%PRESET%"=="x64-msvc" (
    set "OUT_DIR=build_x64\Release"
    set "NEED_NINJA=0"
    set "NEED_CXX="
) else if /i "%PRESET%"=="x86-msvc" (
    set "OUT_DIR=build_x86\Release"
    set "NEED_NINJA=0"
    set "NEED_CXX="
) else (
    echo [ERROR] Unknown preset: "%PRESET%"
    goto :usage
)

set "WINGET_HINT=winget install Kitware.CMake Ninja-build.Ninja MartinStorsjo.LLVM-MinGW.UCRT Git.Git Python.Python.3.13"

where cmake >nul 2>&1
if errorlevel 1 (
    echo [ERROR] cmake not found in PATH.
    echo Install toolchain: %WINGET_HINT%
    exit /b 1
)

where git >nul 2>&1
if errorlevel 1 (
    echo [ERROR] git not found in PATH ^(needed by CMake FetchContent^).
    echo Install toolchain: %WINGET_HINT%
    exit /b 1
)

if "%NEED_NINJA%"=="1" (
    where ninja >nul 2>&1
    if errorlevel 1 (
        echo [ERROR] ninja not found in PATH.
        echo Install toolchain: %WINGET_HINT%
        exit /b 1
    )
)

if not "%NEED_CXX%"=="" (
    where %NEED_CXX% >nul 2>&1
    if errorlevel 1 (
        echo [ERROR] %NEED_CXX% not found in PATH.
        echo Install LLVM-MinGW or use x64-msvc / x86-msvc preset: %WINGET_HINT%
        exit /b 1
    )
)

echo === [1/3] Configure (%PRESET%, game=%GAME%, render=%RENDER%) ===
cmake --preset %PRESET% -DRETROCC_GAME=%GAME% -DRETROCC_RENDER=%RENDER%
if errorlevel 1 exit /b %errorlevel%

echo === [2/3] Build (%PRESET%) ===
cmake --build --preset %PRESET% --parallel
if errorlevel 1 exit /b %errorlevel%

echo === [3/3] Tests (%PRESET%) ===
ctest --preset %PRESET%
if errorlevel 1 exit /b %errorlevel%

where python >nul 2>&1
if not errorlevel 1 (
    python -B tools\check_isolation.py
    if errorlevel 1 exit /b %errorlevel%
)

echo.
echo [OK] Build complete. Output DLL(s) in %OUT_DIR%\:
for %%F in ("%OUT_DIR%\version.dll" "%OUT_DIR%\winmm.dll" "%OUT_DIR%\dinput8.dll") do (
    if exist "%%~F" echo   %%~F
)
exit /b 0

:usage
echo Usage: build.bat ^<x64^|x86^|x64-msvc^|x86-msvc^> [game_profile=_template] [render=auto]
echo.
echo Examples:
echo   build.bat x64 _template
echo   build.bat x86 my_game
echo   build.bat x86-msvc my_game dx9
exit /b 1
