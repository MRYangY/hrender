@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\..\tools\windows\build-target.bat" web-release
if errorlevel 1 exit /b %errorlevel%
call "%~dp0..\..\samples\web-sdk-consumer\build.bat"
exit /b %errorlevel%
