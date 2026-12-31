@echo off
setlocal EnableExtensions DisableDelayedExpansion
if /i "%~1"=="vulkan" goto vulkan
if not "%~1"=="" if /i not "%~1"=="web" goto usage
call "%~dp0..\..\tools\windows\build-target.bat" web-release hello-compute
exit /b %errorlevel%

:vulkan
call "%~dp0..\..\tools\windows\build-target.bat" vulkan-debug hello-compute
exit /b %errorlevel%

:usage
echo Usage: build.bat [web ^| vulkan] 1>&2
exit /b 2
