@echo off
rem Builds the game, out\RcCarsRe.exe: the rebuilt game with the native Direct3D 11 renderer (src\native) instead of the
rem Direct3D 8 emulation (src\render\d3d8emu.c with its backends). Everything else is the game's own sources: the list
rem is read from build_vulkan.bat's SRC line, without the emulation, its backends and the emulation's driver port
rem (drv.c / drv3d.c, replaced by src\native\ndrv.c / ndrv3d.c). The objects go to out\native64, apart from the game's.
rem research\reimpl\testapp_native_render.md has the design and what phase 1 leaves out.
rem Optional argument: the exe to write (default out\RcCarsRe.exe; a test build can go elsewhere while the game runs).
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
set "OUTEXE=%~f1"
cd /d "%~dp0"
if "%OUTEXE%"=="" set "OUTEXE=%CD%\out\RcCarsRe.exe"
if not exist out\native64 mkdir out\native64
if not exist out\native64\lua mkdir out\native64\lua
set SRC=
for /f "tokens=1,* delims==" %%a in ('findstr /b /c:"set SRC=" build_vulkan.bat') do set "SRC=%%b"
if "%SRC%"=="" (echo build_game: no SRC line in build_vulkan.bat & exit /b 1)
set "SRC=%SRC% "
set "SRC=%SRC:src\render\d3d8emu.c =%"
set "SRC=%SRC:src\render\d8d3d11.c =%"
set "SRC=%SRC:src\render\vkrender.c =%"
set "SRC=%SRC:src\render\vkmem.c =%"
set "SRC=%SRC:src\render\vkwin32.c =%"
set "SRC=%SRC:third_party\volk\volk.c =%"
set "SRC=%SRC:src\render\drv.c =%"
set "SRC=%SRC:src\render\drv3d.c =%"
set SRC=%SRC% src\native\nrd3d11.c src\native\nfootik.c src\native\ndrv.c src\native\ndrv3d.c src\native\nd8compat.c src\native\natmo.c src\native\nsmooth.c src\native\nsun.c src\native\nveg.c src\native\nrtread.c src\native\nrain.c src\native\nsnow.c src\native\nsmoke.c src\native\nsss.c src\native\nfur.c src\native\ndirt.c src\native\nwin.c src\native\ngrid.c src\native\nperf.c src\native\njobs.c src\native\nload.c src\native\npropshadow.c src\native\ngndblend.c
set CFLAGS=/nologo /O2 /fp:precise /W3 /Iinclude /Isrc\native /Ithird_party\openxr\sdk\include /Ithird_party\lua\src /Ithird_party\vulkan\include /D_CRT_SECURE_NO_WARNINGS /DRC_NATIVE_RENDER
set XRLIB=third_party\openxr\sdk\native\x64\release
set LUAFILES=third_party\lua\src\lapi.c third_party\lua\src\lcode.c third_party\lua\src\lctype.c third_party\lua\src\ldebug.c third_party\lua\src\ldo.c third_party\lua\src\ldump.c third_party\lua\src\lfunc.c third_party\lua\src\lgc.c third_party\lua\src\llex.c third_party\lua\src\lmem.c third_party\lua\src\lobject.c third_party\lua\src\lopcodes.c third_party\lua\src\lparser.c third_party\lua\src\lstate.c third_party\lua\src\lstring.c third_party\lua\src\ltable.c third_party\lua\src\ltm.c third_party\lua\src\lundump.c third_party\lua\src\lvm.c third_party\lua\src\lzio.c third_party\lua\src\lauxlib.c third_party\lua\src\lbaselib.c third_party\lua\src\lcorolib.c third_party\lua\src\lmathlib.c third_party\lua\src\lstrlib.c third_party\lua\src\ltablib.c third_party\lua\src\lutf8lib.c
if not exist out\native64\lua54.lib (
    cl /nologo /O2 /W3 /c /D_CRT_SECURE_NO_WARNINGS /Fo:out\native64\lua\ %LUAFILES% || exit /b 1
    lib /nologo /OUT:out\native64\lua54.lib out\native64\lua\*.obj || exit /b 1
)
rc /nologo /i res /fo out\native64\rccars.res res\rccars.rc || exit /b 1
cl %CFLAGS% /Fo:out\native64\ /Fe:"%OUTEXE%" %SRC% out\native64\lua54.lib out\native64\rccars.res /link /SUBSYSTEM:WINDOWS /MACHINE:X64 /MAP:out\RcCarsRe.map user32.lib gdi32.lib advapi32.lib ole32.lib oleaut32.lib strmiids.lib winmm.lib d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib dsound.lib windowscodecs.lib mfplat.lib mfreadwrite.lib mfuuid.lib dinput8.lib xinput.lib hid.lib setupapi.lib winhttp.lib shell32.lib %XRLIB%\lib\openxr_loader.lib delayimp.lib /DELAYLOAD:openxr_loader.dll || exit /b 1
echo built %OUTEXE% (x64, native Direct3D 11 renderer)
