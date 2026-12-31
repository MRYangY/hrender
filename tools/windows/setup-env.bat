@echo off
rem Called inside the entry point's SETLOCAL scope.
for %%I in ("%~dp0..\..") do set "HR_ROOT=%%~fI"

if /i "%~1"=="web-release" goto web
if exist "C:\msys64\mingw64\bin\c++.exe" set "PATH=C:\msys64\mingw64\bin;%PATH%"
if /i not "%~1"=="vulkan-debug" exit /b 0
if exist "%HR_ROOT%\build\toolchains\cargo\bin\naga.exe" set "PATH=%HR_ROOT%\build\toolchains\cargo\bin;%PATH%"
if defined VULKAN_SDK if exist "%VULKAN_SDK%\Bin\spirv-val.exe" set "PATH=%VULKAN_SDK%\Bin;%PATH%"
where naga.exe >nul 2>&1
if errorlevel 1 (
    echo ERROR: Put naga-cli 27.0.0 on PATH. 1>&2
    exit /b 1
)
where spirv-val.exe >nul 2>&1
if errorlevel 1 (
    echo ERROR: Install the Vulkan SDK and put spirv-val on PATH. 1>&2
    exit /b 1
)
exit /b 0

:web
if defined EMSDK call :check_emsdk "%EMSDK%"
if defined HR_EMSDK goto activate
call :check_emsdk "%HR_ROOT%\build\toolchains\emsdk"
if defined HR_EMSDK goto activate
echo ERROR: Set EMSDK to an activated Emscripten 4.0.20 SDK directory. 1>&2
exit /b 1

:check_emsdk
set "HR_EMSDK="
set "HR_EMSDK_VERSION="
if not exist "%~1\emsdk_env.bat" exit /b 1
if not exist "%~1\upstream\emscripten\emscripten-version.txt" exit /b 1
set /p HR_EMSDK_VERSION=<"%~1\upstream\emscripten\emscripten-version.txt"
if not "%HR_EMSDK_VERSION:"=%"=="4.0.20" exit /b 1
set "HR_EMSDK=%~1"
exit /b 0

:activate
set "EMSDK=%HR_EMSDK%"
call "%EMSDK%\emsdk_env.bat"
exit /b %errorlevel%
