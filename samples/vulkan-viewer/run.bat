@echo off
setlocal EnableExtensions DisableDelayedExpansion
if not "%~2"=="" if /i not "%~1"=="--smoke" goto usage
if not "%~3"=="" goto usage

call "%~dp0build.bat"
if errorlevel 1 exit /b %errorlevel%
rem Keep the caller's working directory so relative PLY paths still resolve.
if exist "C:\msys64\mingw64\bin\c++.exe" set "PATH=C:\msys64\mingw64\bin;%PATH%"
set "HR_VIEWER=%~dp0..\..\build\vulkan-debug\vulkan-viewer.exe"
if "%~1"=="" goto fixture
if /i "%~1"=="--smoke" goto smoke
"%HR_VIEWER%" "%~1"
exit /b %errorlevel%

:fixture
"%HR_VIEWER%"
exit /b %errorlevel%

:smoke
if "%~2"=="" goto smoke_fixture
"%HR_VIEWER%" --smoke "%~2"
exit /b %errorlevel%

:smoke_fixture
"%HR_VIEWER%" --smoke
exit /b %errorlevel%

:usage
echo Usage: run.bat [--smoke] ["path to scene.ply"] 1>&2
exit /b 2
