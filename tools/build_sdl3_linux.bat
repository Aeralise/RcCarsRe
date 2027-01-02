@echo off
rem Cross-builds SDL 3.4.20 (third_party\sdl3, zlib, unmodified) for x86_64 Linux with Zig (_re\tools\zig, MIT):
rem out\linux\sdl3\libSDL3.so.0 - the LINK-TIME stand-in for build_game_linux.bat and the Linux link probe
rem (tools\linux_link.bat). There are no X11 / Wayland / ALSA / PulseAudio / PipeWire headers here, so this library has
rem only SDL's console-build drivers (offscreen / dummy video, dummy / disk audio); its exported API and symbol versions are SDL's, so a
rem program linked against it runs with the system's / Steam Runtime's libSDL3.so.0 on the Steam Deck. A full Linux
rem SDL (X11 + Wayland + PipeWire, loaded dynamically) needs those headers: see _re\research\reimpl\linux.md.
setlocal
cd /d "%~dp0.."
set ROOT=%CD%
set ZIG=%ROOT%\..\tools\zig\zig-x86_64-windows-0.17.1\zig.exe
set VSCM=C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake
set CMAKE="%VSCM%\CMake\bin\cmake.exe"
set NINJA=%VSCM%\Ninja\ninja.exe
if not exist "%ZIG%" (
    echo no %ZIG%
    exit /b 1
)
if exist out\linux\sdl3\libSDL3.so.0 (
    echo out\linux\sdl3\libSDL3.so.0 exists
    exit /b 0
)
if not exist out\linux\tc mkdir out\linux\tc
if not exist out\linux\zigcache mkdir out\linux\zigcache
rem the compiler wrappers (CMake wants one executable per tool); the caches stay in out\linux\zigcache
> out\linux\tc\zcc.cmd echo @set ZIG_GLOBAL_CACHE_DIR=%ROOT%\out\linux\zigcache
>> out\linux\tc\zcc.cmd echo @set ZIG_LOCAL_CACHE_DIR=%ROOT%\out\linux\zigcache
>> out\linux\tc\zcc.cmd echo @"%ZIG%" cc -target x86_64-linux-gnu.2.31 %%*
> out\linux\tc\zar.cmd echo @set ZIG_GLOBAL_CACHE_DIR=%ROOT%\out\linux\zigcache
>> out\linux\tc\zar.cmd echo @set ZIG_LOCAL_CACHE_DIR=%ROOT%\out\linux\zigcache
>> out\linux\tc\zar.cmd echo @"%ZIG%" ar %%*
> out\linux\tc\zranlib.cmd echo @set ZIG_GLOBAL_CACHE_DIR=%ROOT%\out\linux\zigcache
>> out\linux\tc\zranlib.cmd echo @set ZIG_LOCAL_CACHE_DIR=%ROOT%\out\linux\zigcache
>> out\linux\tc\zranlib.cmd echo @"%ZIG%" ranlib %%*
set TC=%ROOT:\=/%/out/linux/tc
> out\linux\tc\linux.cmake echo set(CMAKE_SYSTEM_NAME Linux)
>> out\linux\tc\linux.cmake echo set(CMAKE_SYSTEM_PROCESSOR x86_64)
>> out\linux\tc\linux.cmake echo set(CMAKE_C_COMPILER "%TC%/zcc.cmd")
>> out\linux\tc\linux.cmake echo set(CMAKE_AR "%TC%/zar.cmd")
>> out\linux\tc\linux.cmake echo set(CMAKE_RANLIB "%TC%/zranlib.cmd")
>> out\linux\tc\linux.cmake echo set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
>> out\linux\tc\linux.cmake echo set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
>> out\linux\tc\linux.cmake echo set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
>> out\linux\tc\linux.cmake echo set(CMAKE_FIND_ROOT_PATH "%TC%/none")
%CMAKE% -S third_party\sdl3 -B out\linux\sdl3\build -G Ninja "-DCMAKE_MAKE_PROGRAM=%NINJA%" ^
    "-DCMAKE_TOOLCHAIN_FILE=%TC%/linux.cmake" ^
    -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF ^
    -DSDL_EXAMPLES=OFF -DSDL_INSTALL=OFF -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_X11=OFF -DSDL_WAYLAND=OFF ^
    -DSDL_KMSDRM=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_ALSA=OFF -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF ^
    -DSDL_JACK=OFF -DSDL_SNDIO=OFF -DSDL_LIBUDEV=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_HIDAPI_LIBUSB=OFF ^
    -DSDL_LIBURING=OFF -DSDL_CAMERA=OFF -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON || exit /b 1
%CMAKE% --build out\linux\sdl3\build || exit /b 1
for /r out\linux\sdl3\build %%f in (libSDL3.so.0) do if exist "%%f" copy /y "%%f" out\linux\sdl3\libSDL3.so.0 >nul
if not exist out\linux\sdl3\libSDL3.so.0 exit /b 1
echo built out\linux\sdl3\libSDL3.so.0 (link-time stand-in)
