@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\tools\windows\build-target.bat" native-debug hrender_gaussian_tests
exit /b %errorlevel%
