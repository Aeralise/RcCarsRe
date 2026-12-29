@echo off
rem Builds and runs the ini equivalence test (tools\initest.c): our src\plat\platini.c against Windows' profile
rem functions, on copies in %1 (a scratch folder) of the files given after it (they are only read).
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if not exist out\initest mkdir out\initest
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Iinclude %NAT% /Fo:out\initest\ /Fe:out\initest\initest.exe tools\initest.c src\plat\platini.c src\modern\inilayout.c src\plat\platsys_win32.c || exit /b 1
out\initest\initest.exe %*
