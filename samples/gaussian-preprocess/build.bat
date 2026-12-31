@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\..\tools\windows\build-target.bat" web-release gaussian-preprocess
exit /b %errorlevel%
