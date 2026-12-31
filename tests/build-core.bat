@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\tools\windows\build-target.bat" native-debug hrender_core_tests
exit /b %errorlevel%
