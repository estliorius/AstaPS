@echo off
setlocal
rem Pick an installed x64 MSVC, even on builders with a different VS release.
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto ready
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%vswhere%" goto missing
for /f "usebackq tokens=*" %%i in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsroot=%%i"
if not defined vsroot goto missing
call "%vsroot%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1
:ready
if /i "%~1"=="configure" goto configure
if /i "%~1"=="build" goto build
echo Usage: native\tools\windows-build.cmd configure or build 1>&2
exit /b 2
:configure
cmake --preset windows
exit /b %errorlevel%
:build
rem Finish independent translation units to report all compiler diagnostics.
cmake --build --preset windows -- -k 0
exit /b %errorlevel%
:missing
echo Install Visual Studio Build Tools with the x64 C++ workload. 1>&2
exit /b 1
