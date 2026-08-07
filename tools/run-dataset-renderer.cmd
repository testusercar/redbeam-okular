@echo off
setlocal
set "REDBEAM_BUILD_ROOT=C:\Users\aaron\Dev Projects\260415 - REDBEAM\okular-redbeam\build-slice1"
set "PATH=%REDBEAM_BUILD_ROOT%\bin;%REDBEAM_BUILD_ROOT%-install\bin;C:\CraftRoot\bin;C:\CraftRoot\build\libs\libbzip2\image-RelWithDebInfo-1.0.8\bin;C:\CraftRoot\build\libs\libb2\image-RelWithDebInfo-0.98.1\bin;C:\CraftRoot\build\libs\brotli\image-RelWithDebInfo-1.1.0\bin;%PATH%"
"%REDBEAM_BUILD_ROOT%\bin\redbeam-takeoff-dataset-renderer.exe" %*
exit /b %errorlevel%
