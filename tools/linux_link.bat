@echo off
rem The Linux link probe (_re\research\reimpl\linux.md): cross-compiles and links out\linux\rcre_linuxprobe, an x86_64
rem Linux ELF made of the SDL3 platform layer (src\plat\plat_sdl.c), the Vulkan surface (src\render\vksdl.c), volk
rem and tools\linuxprobe\main.c, against the link-time libSDL3.so.0 of tools\build_sdl3_linux.bat. Zig 0.17.1
rem (_re\tools\zig, MIT) as `zig cc -target x86_64-linux-gnu.2.31` (glibc 2.31: the Steam Linux Runtime 3 base).
rem The whole game is built by build_game_linux.bat; tools\linux_probe.py lists what still needs Win32.
setlocal
cd /d "%~dp0.."
set ROOT=%CD%
set ZIG="%ROOT%\..\tools\zig\zig-x86_64-windows-0.17.1\zig.exe"
set ZIG_GLOBAL_CACHE_DIR=%ROOT%\out\linux\zigcache
set ZIG_LOCAL_CACHE_DIR=%ROOT%\out\linux\zigcache
if not exist out\linux\sdl3\libSDL3.so.0 (
    call tools\build_sdl3_linux.bat || exit /b 1
)
cd /d "%ROOT%"
if not exist out\linux\probe mkdir out\linux\probe
set CF=-target x86_64-linux-gnu.2.31 -O2 -std=gnu11 -Wall -Wno-unused-function -DRCRE_PLAT_SDL -include msvc.h -Icompat/linux -Iinclude -Isrc/render -Ithird_party/vulkan/include -Ithird_party/volk -Ithird_party/sdl3/include
%ZIG% cc %CF% -c -o out\linux\probe\plat_sdl.o src\plat\plat_sdl.c || exit /b 1
%ZIG% cc %CF% -c -o out\linux\probe\vksdl.o src\render\vksdl.c || exit /b 1
%ZIG% cc %CF% -c -o out\linux\probe\volk.o third_party\volk\volk.c || exit /b 1
%ZIG% cc %CF% -c -o out\linux\probe\main.o tools\linuxprobe\main.c || exit /b 1
%ZIG% cc -target x86_64-linux-gnu.2.31 -o out\linux\rcre_linuxprobe out\linux\probe\plat_sdl.o out\linux\probe\vksdl.o out\linux\probe\volk.o out\linux\probe\main.o out\linux\sdl3\libSDL3.so.0 -ldl -lm -Wl,-rpath,$ORIGIN || exit /b 1
echo linked out\linux\rcre_linuxprobe (x86_64 Linux ELF)
