@echo off
setlocal
set "ROOT=%~dp0"
set "PATH=%ROOT%bin;%PATH%"
set "QT_PLUGIN_PATH=%ROOT%plugins"
set "QML2_IMPORT_PATH=%ROOT%qml"
start "Redbeam Okular" "%ROOT%bin\okular.exe" %*
