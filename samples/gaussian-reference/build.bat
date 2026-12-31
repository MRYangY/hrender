@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\..\tools\windows\build-target.bat" native-debug gaussian-reference
exit /b %errorlevel%
