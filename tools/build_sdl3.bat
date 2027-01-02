@echo off
rem Builds SDL 3.4.20 (third_party\sdl3, zlib, unmodified) once as a static x64 library, out\sdl3\SDL3-static.lib,
rem for the SDL3 platform build build_game_sdl.bat (out\RcCarsRe_sdl.exe). Only the subsystems the platform layer
rem uses are needed (video, events, Vulkan surface, gamepads, audio); the others are built too (SDL's defaults) and
rem left unused.
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if exist out\sdl3\SDL3-static.lib (
    echo out\sdl3\SDL3-static.lib exists
    exit /b 0
)
if not exist out\sdl3 mkdir out\sdl3
cmake -S third_party\sdl3 -B out\sdl3\build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON ^
    -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL=OFF -DSDL_STATIC_PIC=OFF ^
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded || exit /b 1
cmake --build out\sdl3\build --target SDL3-static || exit /b 1
for /r out\sdl3\build %%f in (SDL3-static.lib) do if exist "%%f" copy /y "%%f" out\sdl3\SDL3-static.lib >nul
if not exist out\sdl3\SDL3-static.lib exit /b 1
echo built out\sdl3\SDL3-static.lib
