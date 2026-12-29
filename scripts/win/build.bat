@echo off
setlocal
set "ROOT=%~dp0..\.."
set "BUILD=%ROOT%\build\windows-release"
cmake -S "%ROOT%" -B "%BUILD%" -A x64 -D CMAKE_BUILD_TYPE=Release && cmake --build "%BUILD%" --config Release --target ScaleRemapper_Standalone ScaleRemapper_VST3
exit /b %errorlevel%
