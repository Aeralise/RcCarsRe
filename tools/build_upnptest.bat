@echo off
rem Builds and runs the UPnP client's offline parser test (tools\upnptest.c, src\net\upnpc.c): no network traffic.
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if not exist out\initest mkdir out\initest
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /D_WINSOCK_DEPRECATED_NO_WARNINGS /Iinclude /Fo:out\initest\ /Fe:out\initest\upnptest.exe tools\upnptest.c src\net\upnpc.c ws2_32.lib || exit /b 1
out\initest\upnptest.exe
