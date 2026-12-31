@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\..\tools\windows\build-target.bat" vulkan-debug vulkan-viewer
exit /b %errorlevel%
