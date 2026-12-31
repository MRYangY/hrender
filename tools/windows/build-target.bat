@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "HR_PRESET=%~1"
if not defined HR_PRESET exit /b 2

call "%~dp0setup-env.bat" "%HR_PRESET%"
if errorlevel 1 exit /b %errorlevel%
pushd "%HR_ROOT%" || exit /b 1
call :build "%~2" "%~3" "%~4"
set "HR_RESULT=%errorlevel%"
popd
exit /b %HR_RESULT%

:build
if exist "build\%HR_PRESET%\CMakeCache.txt" goto configure
if not exist "build\dependencies\glm-1.0.1\CMakeLists.txt" goto configure
cmake --preset "%HR_PRESET%" "-DFETCHCONTENT_SOURCE_DIR_GLM=%HR_ROOT%/build/dependencies/glm-1.0.1"
if errorlevel 1 exit /b %errorlevel%
goto compile

:configure
cmake --preset "%HR_PRESET%"
if errorlevel 1 exit /b %errorlevel%

:compile
if "%~1"=="" (
    cmake --build --preset "%HR_PRESET%"
) else (
    cmake --build --preset "%HR_PRESET%" --target %~1 %~2 %~3
)
exit /b %errorlevel%
