@echo off
setlocal EnableExtensions DisableDelayedExpansion
call "%~dp0..\..\bindings\web\build.bat"
if errorlevel 1 exit /b %errorlevel%

pushd "%~dp0..\.." || exit /b 1
call :build
set "HR_RESULT=%errorlevel%"
popd
exit /b %HR_RESULT%

:build
for /f "delims=" %%V in ('node -p "require('./bindings/web/package.json').version"') do set "HR_VERSION=%%V"
if not defined HR_VERSION exit /b 1
set "HR_PACKAGE=hrender-web-%HR_VERSION%"
for /f "usebackq tokens=1,2" %%H in ("build\windows-sdk\%HR_PACKAGE%.sha256") do if "%%I"=="%HR_PACKAGE%.tgz" set "HR_HASH=%%H"
if not defined HR_HASH exit /b 1
rem Use a different install directory when the tarball changes, even at the same version.
set "HR_CONSUMER=build\windows-sdk-consumer\%HR_HASH:~0,16%"
python tools\prepare_sdk_consumer.py "build\windows-sdk\%HR_PACKAGE%.tgz" --out "%HR_CONSUMER%"
if errorlevel 1 exit /b %errorlevel%
pushd "%HR_CONSUMER%" || exit /b 1
call npm.cmd install --prefer-offline --ignore-scripts --no-package-lock --no-audit --no-fund
set "HR_INSTALL=%errorlevel%"
if "%HR_INSTALL%"=="0" call npm.cmd run build
if "%HR_INSTALL%"=="0" set "HR_INSTALL=%errorlevel%"
popd
exit /b %HR_INSTALL%
