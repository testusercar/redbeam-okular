@echo off
setlocal

call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64
if errorlevel 1 exit /b %errorlevel%

set "REDBEAM_BUILD_ROOT=C:\Users\aaron\Dev Projects\260415 - REDBEAM\okular-redbeam\build-slice1"
set "PATH=%REDBEAM_BUILD_ROOT%\bin;%REDBEAM_BUILD_ROOT%-install\bin;C:\CraftRoot\bin;C:\CraftRoot\build\libs\libbzip2\image-RelWithDebInfo-1.0.8\bin;C:\CraftRoot\build\libs\libb2\image-RelWithDebInfo-0.98.1\bin;C:\CraftRoot\build\libs\brotli\image-RelWithDebInfo-1.1.0\bin;%PATH%"
set "QT_QPA_PLATFORM=offscreen"

"C:\CraftRoot\dev-utils\cmake-base\bin\ctest.exe" --test-dir "%REDBEAM_BUILD_ROOT%" -R "redbeamtakeoff(inference|renderprofile)test" --output-on-failure
exit /b %errorlevel%
