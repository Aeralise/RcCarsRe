@echo off
rem Builds the glslang reference compiler (third_party\glslang 16.6.0, unmodified) once into out\tools\glslang.exe.
rem It is only a build-time tool: tools\build_shaders.bat compiles src\render\shaders\*.glsl into SPIR-V and writes the
rem generated header src\render\vkshaders.h (committed, so the game's build_vulkan.bat never needs glslang).
rem No SPIRV-Tools (ENABLE_OPT=OFF): the SPIR-V is not optimised by spirv-opt; the driver optimises it anyway.
setlocal
set VCVARS="C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% >nul || exit /b 1
cd /d "%~dp0.."
if exist out\tools\glslang.exe (
    echo out\tools\glslang.exe exists
    exit /b 0
)
if not exist out\tools mkdir out\tools
cmake -S third_party\glslang -B out\tools\glslang-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_OPT=OFF ^
    -DGLSLANG_TESTS=OFF -DGLSLANG_ENABLE_INSTALL=OFF -DENABLE_GLSLANG_BINARIES=ON -DENABLE_HLSL=OFF ^
    -DBUILD_SHARED_LIBS=OFF -DENABLE_SPVREMAPPER=OFF -DBUILD_EXTERNAL=OFF || exit /b 1
cmake --build out\tools\glslang-build --target glslang-standalone || exit /b 1
for /r out\tools\glslang-build %%f in (glslang.exe) do if exist "%%f" copy /y "%%f" out\tools\glslang.exe >nul
if not exist out\tools\glslang.exe exit /b 1
echo built out\tools\glslang.exe
