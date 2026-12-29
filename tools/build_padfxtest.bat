@echo off
rem Builds out\padfxtest.exe: the pads' feedback (src\modern\padfx.c, padhid.c) tested without the game and without a pad.
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0.."
if not exist out\padfxtest mkdir out\padfxtest
cl /nologo /O2 /fp:precise /W3 /Iinclude /D_CRT_SECURE_NO_WARNINGS /Fo:out\padfxtest\ /Fe:out\padfxtest.exe tools\padfxtest.c src\modern\padfx.c src\modern\padhid.c src\modern\inflate.c || exit /b 1
echo built out\padfxtest.exe
