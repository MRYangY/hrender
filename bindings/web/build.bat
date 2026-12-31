@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\..\tools\windows\setup-env.bat" web-release
if errorlevel 1 exit /b %errorlevel%
pushd "%HR_ROOT%" || exit /b 1
call :build
set "HR_RESULT=%errorlevel%"
popd
exit /b %HR_RESULT%

:build
call "tools\windows\build-target.bat" web-release hrender_web
if errorlevel 1 exit /b %errorlevel%
call npm.cmd ci --prefix "bindings\web" --prefer-offline --no-audit --no-fund
if errorlevel 1 exit /b %errorlevel%
call npm.cmd run build --prefix "bindings\web"
if errorlevel 1 exit /b %errorlevel%
python tools\package_web_sdk.py pack --candidate --out build\windows-sdk
if errorlevel 1 exit /b %errorlevel%
python tools\package_web_sdk.py verify --out build\windows-sdk
exit /b %errorlevel%
