@echo off
rem Builds and runs the software mixer's offline test (tools\sndmixtest.c, src\sound\sndmix.c; include\sndmix.h):
rem the gain rules and a 3D fly-by of a game sound rendered to out\linux\sndmix_flyby.wav (nothing is played).
rem The SDL device glue src\sound\sndmix_sdl.c is compiled with it as a build check (not called).
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if not exist out\linux\sndmix mkdir out\linux\sndmix
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Iinclude /Ithird_party\sdl3\include /c /Fo:out\linux\sndmix\ src\sound\sndmix_sdl.c || exit /b 1
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Iinclude /Fo:out\linux\sndmix\ /Fe:out\linux\sndmix\sndmixtest.exe tools\sndmixtest.c src\sound\sndmix.c src\sound\sndmixx.c || exit /b 1
set IN=%1
if "%IN%"=="" set IN=D:\Games\RcCars\Sound\Motor_flying2.au
out\linux\sndmix\sndmixtest.exe "%IN%" out\linux\sndmix_flyby.wav
