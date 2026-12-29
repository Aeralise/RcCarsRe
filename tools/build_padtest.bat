@echo off
rem Builds padtest.exe (tools\padtest.c), the DualSense test the user runs himself, into the folder %1 (default out\padtest).
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0.."
set DIR=%~1
if "%DIR%"=="" set DIR=out\padtest
if not exist "%DIR%" mkdir "%DIR%"
if not exist out\padtest_obj mkdir out\padtest_obj
cl /nologo /utf-8 /O2 /W3 /MT /Iinclude /D_CRT_SECURE_NO_WARNINGS /Fo:out\padtest_obj\ /Fe:"%DIR%\padtest.exe" tools\padtest.c src\modern\padfx.c src\modern\padhid.c src\modern\inflate.c /link hid.lib setupapi.lib winmm.lib || exit /b 1
echo built %DIR%\padtest.exe
