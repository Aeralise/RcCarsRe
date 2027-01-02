@echo off
rem Builds the SDL3 platform build of the rebuilt game, out\RcCarsRe_sdl.exe (x64, Windows; phase 2 of the Linux /
rem Steam Deck plan, _re\research\reimpl\linux.md). The same sources as build_vulkan.bat (its SRC line is read from
rem there, so new sources need to be added in one place only), with the SDL3 platform layer instead of the Win32 one:
rem   src\plat\plat_win32.c -> src\plat\plat_sdl.c   (window, event loop, keyboard / text / mouse, clock, error box)
rem   src\render\vkwin32.c  -> src\render\vksdl.c    (the Vulkan surface through SDL_Vulkan_CreateSurface)
rem and RCRE_PLAT_SDL defined. The renderer is Vulkan (Direct3D 11 only as the fallback when Vulkan cannot start).
rem SDL 3.4.20 (third_party\sdl3, zlib) is linked statically: tools\build_sdl3.bat builds out\sdl3\SDL3-static.lib once.
rem The exe reads RcCarsRe.ini next to itself, like out\RcCarsRe.exe (in out\ they share the user's ini).
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
cd /d "%~dp0"
if not exist out\sdl3\SDL3-static.lib (
    call tools\build_sdl3.bat || exit /b 1
)
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0"
for /f "delims=" %%l in ('findstr /b /c:"set SRC=" build_vulkan.bat') do %%l
if not defined SRC exit /b 1
set SRC=%SRC:src\plat\plat_win32.c=src\plat\plat_sdl.c%
set SRC=%SRC:src\render\vkwin32.c=src\render\vksdl.c%
rem the pads through SDL_Gamepad (gamepad.c's SDL part): no DirectInput joysticks, no PadSpeaker / PadHaptics
set SRC=%SRC:src\core\inpdi.c=src\core\inpdi_sdl.c%
set SRC=%SRC:src\modern\padspk.c=src\modern\padspk_sdl.c%
rem the sound effects on SDL audio: snd.c includes dsmix.h (DirectSound's subset) over the software mixer; the
rem music: music.c includes dshowmix.h (DirectShow's subset) over dr_mp3 (third_party\dr_libs), src\sound\musmix.c
rem (src\sound\sndmix.c itself is in build_vulkan.bat's list since 2026-11-17: the Win32 build's own tunnel reverb)
set SRC=%SRC% src\sound\sndmix_sdl.c src\sound\musmix.c src\game\introvid_sdl.c
if not exist out\game64sdl\lua mkdir out\game64sdl\lua
set CFLAGS=/nologo /O2 /fp:precise /W3 /Iinclude /Ithird_party\openxr\sdk\include /Ithird_party\lua\src /Ithird_party\vulkan\include /Ithird_party\volk /Ithird_party\sdl3\include /Ithird_party\dr_libs /Ithird_party\pl_mpeg /D_CRT_SECURE_NO_WARNINGS /DRCRE_PLAT_SDL
set XRLIB=third_party\openxr\sdk\native\x64\release
set LUAFILES=third_party\lua\src\lapi.c third_party\lua\src\lcode.c third_party\lua\src\lctype.c third_party\lua\src\ldebug.c third_party\lua\src\ldo.c third_party\lua\src\ldump.c third_party\lua\src\lfunc.c third_party\lua\src\lgc.c third_party\lua\src\llex.c third_party\lua\src\lmem.c third_party\lua\src\lobject.c third_party\lua\src\lopcodes.c third_party\lua\src\lparser.c third_party\lua\src\lstate.c third_party\lua\src\lstring.c third_party\lua\src\ltable.c third_party\lua\src\ltm.c third_party\lua\src\lundump.c third_party\lua\src\lvm.c third_party\lua\src\lzio.c third_party\lua\src\lauxlib.c third_party\lua\src\lbaselib.c third_party\lua\src\lcorolib.c third_party\lua\src\lmathlib.c third_party\lua\src\lstrlib.c third_party\lua\src\ltablib.c third_party\lua\src\lutf8lib.c
cl /nologo /O2 /W3 /c /D_CRT_SECURE_NO_WARNINGS /Fo:out\game64sdl\lua\ %LUAFILES% || exit /b 1
lib /nologo /OUT:out\game64sdl\lua54.lib out\game64sdl\lua\*.obj || exit /b 1
rc /nologo /i res /fo out\game64sdl\rccars.res res\rccars.rc || exit /b 1
set SDLLIBS=out\sdl3\SDL3-static.lib imm32.lib version.lib uuid.lib shell32.lib
cl %CFLAGS% /Fo:out\game64sdl\ /Fe:out\RcCarsRe_sdl.exe %SRC% out\game64sdl\lua54.lib out\game64sdl\rccars.res %SDLLIBS% /link /SUBSYSTEM:WINDOWS /MACHINE:X64 /MAP:out\RcCarsRe_sdl.map user32.lib gdi32.lib advapi32.lib ole32.lib oleaut32.lib strmiids.lib winmm.lib d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib dsound.lib windowscodecs.lib mfplat.lib mfreadwrite.lib mfuuid.lib dinput8.lib xinput.lib hid.lib setupapi.lib winhttp.lib shell32.lib %XRLIB%\lib\openxr_loader.lib delayimp.lib /DELAYLOAD:openxr_loader.dll || exit /b 1
if not exist out\openxr_loader.dll copy /y %XRLIB%\bin\openxr_loader.dll out\openxr_loader.dll >nul
echo built out\RcCarsRe_sdl.exe (x64, SDL3)
