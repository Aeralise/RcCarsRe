@echo off
rem Builds and runs tools\sha256test.c (src\plat\sha256.c against the FIPS vectors and BCrypt).
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if not exist out\initest mkdir out\initest
cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Fo:out\initest\ /Fe:out\initest\sha256test.exe tools\sha256test.c src\plat\sha256.c bcrypt.lib || exit /b 1
out\initest\sha256test.exe
