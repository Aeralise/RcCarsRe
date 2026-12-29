@echo off
rem Builds and runs the offline test of the Linux path resolution (tools\pathtest.c, src\plat\pathfold.c): a made-up
rem case-sensitive tree in memory; no file is touched.
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if not exist out\initest mkdir out\initest
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Iinclude /Fo:out\initest\ /Fe:out\initest\pathtest.exe tools\pathtest.c src\plat\pathfold.c || exit /b 1
out\initest\pathtest.exe
