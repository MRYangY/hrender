@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\tools\windows\build-target.bat" native-debug hrender_core_tests hrender_gaussian_tests hrender_rhi_tests
exit /b %errorlevel%
