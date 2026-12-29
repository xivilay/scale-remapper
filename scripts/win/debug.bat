@echo off
setlocal
set "ROOT=%~dp0..\.."
set "BUILD=%ROOT%\build\windows-debug"
cmake -S "%ROOT%" -B "%BUILD%" -A x64 -D CMAKE_BUILD_TYPE=Debug && cmake --build "%BUILD%" --config Debug --target ScaleRemapperDev_Standalone ScaleRemapperDev_VST3
exit /b %errorlevel%
