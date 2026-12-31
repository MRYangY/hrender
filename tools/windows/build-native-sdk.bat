@echo off
setlocal EnableExtensions DisableDelayedExpansion
if /i "%~1"=="vulkan" goto vulkan
if not "%~1"=="" goto usage
call "%~dp0build-target.bat" native-release hrender_engine
exit /b %errorlevel%

:vulkan
call "%~dp0build-target.bat" vulkan-debug hrender_engine
exit /b %errorlevel%

:usage
echo Usage: build-native-sdk.bat [vulkan] 1>&2
exit /b 2
